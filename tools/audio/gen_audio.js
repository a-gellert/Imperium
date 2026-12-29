// Synthesized sounds of the game, made from nothing but arithmetic: no samples, no licences, the same bytes of PCM every time.
//   node tools/audio/gen_audio.js [--wav <dir>]
// Writes clients/defold/assets/sounds/*.ogg (needs ffmpeg in PATH) and main/sounds.go, the object that holds them.
// Battle sounds are recorded instead (tools/audio/build_samples.js, credits in SAMPLES.md): their .ogg files are kept
// as they are and only the entry in sounds.go is written here, so the order of components stays the same.
// --wav keeps the raw files for listening. What plays when is decided by clients/defold/lua/sounds.lua.
'use strict';
const fs = require('fs'), path = require('path'), os = require('os'), { spawnSync } = require('child_process');

const ROOT = path.resolve(__dirname, '..', '..'), CLIENT = path.join(ROOT, 'clients', 'defold');
const RECORDED = new Set(Object.keys(require('./build_samples.js').RECIPES));
const OUT = path.join(CLIENT, 'assets', 'sounds');
const RATE = 22050, TAU = Math.PI * 2;

// ------------------------------------------------------------------ small tools
let seed = 1;
const reseed = (n) => { seed = n >>> 0; };
function rnd() {  // mulberry32
  seed = (seed + 0x6D2B79F5) >>> 0;
  let t = seed;
  t = Math.imul(t ^ (t >>> 15), t | 1);
  t ^= t + Math.imul(t ^ (t >>> 7), t | 61);
  return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
}
const noise = () => rnd() * 2 - 1;
const buf = (s) => new Float32Array(Math.round(s * RATE));
const clamp = (v, a, b) => Math.max(a, Math.min(b, v));

function mixIn(to, from, at, gain = 1, wrap = false) {
  const o = Math.round(at * RATE);
  for (let i = 0; i < from.length; i++) {
    const k = wrap ? (o + i) % to.length : o + i;
    if (k >= 0 && k < to.length) to[k] += from[i] * gain;
  }
  return to;
}
// Two-pole filter (RBJ): 'low', 'high' or 'band'. `freq` may be a function of time in seconds.
function filter(x, kind, freq, q = 0.7) {
  const y = new Float32Array(x.length);
  let b0, b1, b2, a1, a2, x1 = 0, x2 = 0, y1 = 0, y2 = 0;
  const set = (f) => {
    const w = TAU * clamp(f, 20, RATE * 0.45) / RATE, c = Math.cos(w), al = Math.sin(w) / (2 * q), a0 = 1 + al;
    if (kind === 'low') { b1 = (1 - c) / a0; b0 = b2 = b1 / 2; }
    if (kind === 'high') { b1 = -(1 + c) / a0; b0 = b2 = -b1 / 2; }
    if (kind === 'band') { b0 = al / a0; b1 = 0; b2 = -b0; }
    a1 = -2 * c / a0; a2 = (1 - al) / a0;
  };
  const moving = typeof freq === 'function';
  set(moving ? freq(0) : freq);
  for (let i = 0; i < x.length; i++) {
    if (moving && i % 32 === 0) set(freq(i / RATE));
    const v = b0 * x[i] + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
    x2 = x1; x1 = x[i]; y2 = y1; y1 = v; y[i] = v;
  }
  return y;
}
const hiss = (s) => buf(s).map(noise);
const shape = (x, env) => x.map((v, i) => v * env(i / RATE));
// attack, then an exponential fall; `end` closes it without a click
const hit = (attack, fall, end) => (t) => Math.min(1, t / attack) * Math.exp(-Math.max(0, t - attack) / fall) * (end ? clamp((end - t) / 0.03, 0, 1) : 1);
const swell = (len, a, r) => (t) => clamp(t / a, 0, 1) * clamp((len - t) / r, 0, 1);
function add(...list) {
  const out = new Float32Array(Math.max(...list.map((l) => l.length)));
  for (const l of list) for (let i = 0; i < l.length; i++) out[i] += l[i];
  return out;
}
const gain = (x, g) => x.map((v) => v * g);
// A few echoes: the open field, not a room.
function space(x, wet = 0.25, tail = 0.35) {
  const out = new Float32Array(x.length + Math.round(tail * RATE));
  out.set(x);
  const soft = filter(x, 'low', 2600);
  for (const [t, g] of [[0.043, 0.7], [0.071, 0.55], [0.113, 0.45], [0.167, 0.32], [0.241, 0.2]]) mixIn(out, soft, t, g * wet);
  return out;
}
// Makes the end run into the beginning.
function loop(x, fade) {
  const n = Math.round(fade * RATE), len = x.length - n, out = x.slice(0, len);
  for (let i = 0; i < n; i++) {
    const k = i / n;
    out[i] = x[i] * Math.sqrt(k) + x[len + i] * Math.sqrt(1 - k);
  }
  return out;
}

// ------------------------------------------------------------------ what things sound like
// Iron on iron or on bronze: partials that do not agree with each other, and a scratch.
function clink(base, fall, bright = 1) {
  const len = fall * 5, x = buf(len);
  const parts = [1, 2.32, 3.87, 5.21, 6.9, 8.4].map((r, i) => ({ f: base * r * (1 + (rnd() - 0.5) * 0.05), a: Math.pow(0.72, i) * (i > 2 ? bright : 1), d: fall / (1 + i * 0.5), p: rnd() * TAU }));
  for (const p of parts) if (p.f < RATE * 0.45) for (let i = 0; i < x.length; i++) x[i] += Math.sin(TAU * p.f * i / RATE + p.p) * p.a * Math.exp(-i / RATE / p.d);
  const scratch = shape(filter(hiss(0.06), 'high', 3000), hit(0.001, 0.012));
  return add(shape(gain(x, 0.3), hit(0.0015, 10, len)), gain(scratch, 0.6));
}
function thump(f0, f1, fall) {
  const x = buf(fall * 5);
  let ph = 0;
  for (let i = 0; i < x.length; i++) {
    const t = i / RATE;
    ph += TAU * (f1 + (f0 - f1) * Math.exp(-t * 28)) / RATE;
    x[i] = Math.sin(ph) * Math.min(1, t / 0.002) * Math.exp(-t / fall);
  }
  return x;
}
const thud = () => add(gain(thump(170 + rnd() * 60, 60, 0.05), 0.9), shape(filter(hiss(0.12), 'low', 700), hit(0.002, 0.025)));
// A crowd: many throats, each with its own pitch, through the same mouth.
function crowd(len, voices, pitch, vowels, env) {
  const sum = buf(len);
  for (let v = 0; v < voices; v++) {
    const base = 105 * Math.pow(2, (rnd() - 0.35) * 0.95), late = rnd() * 0.12, wob = 4 + rnd() * 3, dep = 0.012 + rnd() * 0.02, ph0 = rnd() * TAU, rough = 0.2 + rnd() * 0.35;
    let ph = rnd(), last = 0;
    for (let i = 0; i < sum.length; i++) {
      const t = i / RATE - late;
      if (t < 0) continue;
      ph += base * pitch(t / len) * (1 + Math.sin(TAU * wob * t + ph0) * dep) / RATE;
      ph -= Math.floor(ph);
      last += (noise() - last) * 0.4;
      sum[i] += ((1 - 2 * ph) * (1 - rough) + last * rough) / Math.sqrt(voices) * env(t);
    }
  }
  const mouth = vowels.map(([f, q, g]) => gain(filter(sum, 'band', typeof f === 'function' ? (t) => f(t / len) : f, q), g));
  return add(...mouth, gain(filter(sum, 'low', 350), 0.25));
}
// Cornu and tuba: a brass spectrum that opens as the note swells.
function brass(notes) {
  const len = Math.max(...notes.map((n) => n.at + n.len)) + 0.05, out = buf(len);
  for (const n of notes) {
    for (const [cents, g] of [[0, 1], [7, 0.6], [-9, 0.5]]) {
      const x = buf(n.len), f = n.f * Math.pow(2, cents / 1200), env = swell(n.len, n.a || 0.06, n.r || 0.14);
      let ph = 0;
      for (let i = 0; i < x.length; i++) {
        const t = i / RATE, e = env(t);
        const slide = 1 - 0.045 * Math.exp(-t * 26) + (n.fall ? -n.fall * clamp((t - n.len * 0.55) / (n.len * 0.45), 0, 1) : 0);
        ph += TAU * f * slide * (1 + Math.sin(TAU * 5.1 * t) * 0.004 * clamp(t * 3 - 0.6, 0, 1)) / RATE;
        let v = 0;
        for (let h = 1; h <= 9 && f * h < RATE * 0.45; h++) v += Math.sin(ph * h) * Math.pow(0.45 + 0.42 * e, h - 1) * (h === 1 ? 0.8 : 1);
        x[i] = v * e;
      }
      mixIn(out, x, n.at, g * 0.14 * (n.g || 1));
    }
  }
  return add(out, gain(shape(filter(hiss(len), 'band', 900, 0.8), (t) => Math.abs(out[Math.min(out.length - 1, Math.round(t * RATE))]) * 0.6), 0.5));
}
function gallop(len, beats, wrap) {
  const x = buf(len);
  for (let b = 0; b < beats; b++) for (const [d, g] of [[0, 0.7], [0.085, 0.8], [0.2, 1]]) {
    const hoof = add(gain(thump(210, 75, 0.028), g), gain(shape(filter(hiss(0.07), 'band', 900 + rnd() * 700, 1), hit(0.001, 0.014)), g * 1.4));
    mixIn(x, hoof, (b + rnd() * 0.05) * len / beats + d, 0.7 + rnd() * 0.3, wrap);
  }
  return x;
}

// ------------------------------------------------------------------ the list
const D = 146.8, G = 196, A = 220, d = 293.7, f = 349.2, a = 440;
const SOUNDS = {
  // interface
  click: () => add(gain(thump(900, 420, 0.012), 0.5), shape(filter(hiss(0.03), 'band', 2400, 1.2), hit(0.0006, 0.005))),
  order: () => { const x = buf(0.42); mixIn(x, thump(190, 96, 0.07), 0, 0.8); mixIn(x, thump(240, 120, 0.08), 0.11, 1); mixIn(x, shape(filter(hiss(0.1), 'band', 1500, 0.8), hit(0.001, 0.016)), 0.11, 0.5); return x; },
  pick: () => add(gain(clink(980, 0.05, 0.5), 0.5), gain(thump(300, 170, 0.03), 0.4)),
  refuse: () => { const x = buf(0.36); mixIn(x, thump(150, 84, 0.06), 0, 1); mixIn(x, thump(120, 66, 0.08), 0.13, 1); return x; },
  // signals
  horn_attack: () => space(brass([{ f: D * 1.0, at: 0, len: 0.34 }, { f: A, at: 0.32, len: 0.3 }, { f: d, at: 0.6, len: 1.0, a: 0.09, r: 0.4 }]), 0.4, 0.5),
  horn_rout: () => space(brass([{ f: d, at: 0, len: 0.5, fall: 0.02 }, { f: A, at: 0.46, len: 0.5, fall: 0.03 }, { f: D, at: 0.92, len: 0.95, fall: 0.09, r: 0.5 }]), 0.4, 0.5),
  victory: () => space(brass([{ f: D, at: 0, len: 0.26 }, { f: A, at: 0.24, len: 0.26 }, { f: d, at: 0.48, len: 0.4 }, { f: A, at: 0.86, len: 0.2 }, { f: d, at: 1.05, len: 0.3 }, { f: f * 1.06, at: 1.34, len: 0.3 }, { f: a, at: 1.62, len: 1.3, r: 0.7 }, { f: d, at: 1.62, len: 1.3, r: 0.7, g: 0.7 }, { f: A, at: 1.62, len: 1.3, r: 0.7, g: 0.5 }]), 0.4, 0.6),
  defeat: () => space(brass([{ f: A, at: 0, len: 0.7, a: 0.12, r: 0.3 }, { f: G * 0.89, at: 0.66, len: 0.7, a: 0.12, r: 0.3 }, { f: D, at: 1.32, len: 1.5, a: 0.14, r: 0.9, fall: 0.03 }, { f: D * 0.5, at: 1.32, len: 1.5, a: 0.2, r: 0.9, g: 0.8 }]), 0.45, 0.6),
  // men
  cry_charge: () => space(crowd(1.7, 22, (k) => 1.05 + 0.75 * Math.sin(Math.min(1, k * 1.6) * Math.PI / 2) - k * 0.25, [[(k) => 620 + 260 * k, 4, 3], [(k) => 1150 + 120 * k, 5, 2], [2600, 5, 0.9]], swell(1.62, 0.16, 0.8)), 0.35),
  cry_rout: () => space(crowd(1.6, 12, (k) => 1.9 - 0.95 * k, [[(k) => 760 - 260 * k, 4, 3], [(k) => 1300 - 300 * k, 5, 1.8], [2500, 5, 0.7]], (t) => swell(1.5, 0.07, 1)(t) * (0.75 + 0.25 * Math.sin(t * 21))), 0.35),
  // arms
  clash1: () => { reseed(11); const x = clink(720, 0.09); return space(add(x, gain(thud(), 0.5)), 0.2, 0.2); },
  clash2: () => { reseed(12); const x = buf(0.6); mixIn(x, clink(1040, 0.06), 0, 0.8); mixIn(x, clink(830, 0.08), 0.07, 1); return space(x, 0.2, 0.2); },
  clash3: () => { reseed(13); const x = buf(0.5); mixIn(x, thud(), 0, 1); mixIn(x, clink(560, 0.05, 0.5), 0.015, 0.7); return space(x, 0.2, 0.2); },
  impact: () => {
    const x = buf(1.5);
    mixIn(x, thump(130, 38, 0.19), 0, 1.5);
    mixIn(x, shape(filter(hiss(0.6), 'low', 480), hit(0.004, 0.13)), 0, 2.2);
    for (let i = 0; i < 26; i++) { const t = Math.pow(rnd(), 1.8) * 0.75; mixIn(x, rnd() < 0.5 ? thud() : clink(520 + rnd() * 700, 0.03 + rnd() * 0.05), t, (0.75 - t * 0.6) * (0.4 + rnd() * 0.5)); }
    return space(x, 0.3, 0.3);
  },
  volley: () => {
    const x = buf(1.15);
    for (let i = 0; i < 13; i++) {
      const t = rnd() * 0.22, fr = 150 + rnd() * 90;
      mixIn(x, shape(buf(0.12).map((_, k) => Math.sin(TAU * fr * k / RATE) + 0.5 * Math.sin(TAU * fr * 2.4 * k / RATE)), hit(0.001, 0.02)), t, 0.28);
      mixIn(x, shape(filter(hiss(0.62), 'band', (s) => 3100 - 2300 * s, 1.6), (s) => Math.sin(Math.min(1, s / 0.6) * Math.PI) ** 2), t + 0.02, 0.5);
    }
    return x;
  },
  arrows_hit: () => { const x = buf(0.7); for (let i = 0; i < 11; i++) mixIn(x, add(gain(thud(), 0.7), gain(shape(filter(hiss(0.05), 'band', 1900 + rnd() * 900, 2), hit(0.0008, 0.008)), 1.2)), rnd() * 0.45, 0.3 + rnd() * 0.5); return x; },
  // what goes on for as long as it lasts
  wind: () => {
    const len = 7, n = hiss(len + 1.5);
    const low = filter(n, 'low', 420, 0.5), air = filter(n, 'band', (t) => 700 + 260 * Math.sin(TAU * t / len) + 120 * Math.sin(TAU * 3 * t / len), 1.4);
    const x = add(low, gain(air, 0.9));
    for (let b = 0; b < 5; b++) {  // a lark far away
      const at = 0.8 + b * 1.25 + rnd() * 0.5, fr = 3300 + rnd() * 900;
      for (let k = 0; k < 3 + rnd() * 3; k++) mixIn(x, shape(buf(0.07).map((_, i) => Math.sin(TAU * (fr + 500 * Math.sin(i / 260)) * i / RATE)), swell(0.07, 0.015, 0.04)), at + k * 0.1, 0.05);
    }
    return loop(x, 1.5);
  },
  march: () => {
    const len = 2.4, x = buf(len);
    for (let b = 0; b < 4; b++) {
      const t = b * 0.6;
      mixIn(x, thump(118, 58, 0.13), t, b % 2 ? 0.55 : 0.95, true);
      if (b === 3) for (const e of [0.2, 0.4]) mixIn(x, thump(132, 70, 0.07), t + e, 0.45, true);
      for (let i = 0; i < 16; i++) mixIn(x, shape(filter(hiss(0.09), 'band', 420 + rnd() * 900, 0.9), hit(0.004, 0.02)), t + rnd() * 0.11 + (i % 2) * 0.3, 0.34, true);
      for (let i = 0; i < 3; i++) mixIn(x, clink(1500 + rnd() * 900, 0.018, 0.4), t + rnd() * 0.5, 0.06, true);
    }
    return x;
  },
  hooves: () => { const x = buf(1.8); for (let i = 0; i < 6; i++) mixIn(x, gallop(1.8, 4, true), rnd() * 0.45, 0.55, true); return x; },
  melee: () => {
    const len = 5.2, x = buf(len);
    for (let i = 0; i < 74; i++) {
      const k = rnd();
      mixIn(x, k < 0.5 ? clink(520 + rnd() * 900, 0.025 + rnd() * 0.06, 0.8) : k < 0.86 ? thud() : clink(1500 + rnd() * 600, 0.03, 0.4), rnd() * len, 0.16 + rnd() * rnd() * 0.6, true);
    }
    const roar = loop(crowd(len + 1, 20, (k) => 1.1 + 0.12 * Math.sin(k * 25) + 0.08 * Math.sin(k * 41), [[640, 3, 2.4], [1120, 4, 1.5], [2400, 4, 0.6]], (t) => 0.75 + 0.25 * Math.sin(t * 3.1)), 1);
    for (let i = 0; i < 7; i++) mixIn(x, crowd(0.5, 1, (k) => 1.5 - 0.5 * k, [[700, 4, 3], [1250, 5, 2]], swell(0.42, 0.03, 0.3)), rnd() * len, 0.5, true);
    return mixIn(x, roar, 0, 0.75);
  },
  // at the walls
  ram: () => {
    const x = buf(1.1);
    mixIn(x, thump(92, 41, 0.16), 0, 1.6);
    mixIn(x, shape(filter(hiss(0.3), 'band', 310, 0.9), hit(0.002, 0.045)), 0, 1.8);
    for (let i = 0; i < 5; i++) mixIn(x, gain(thump(240 + rnd() * 160, 150, 0.02), 0.35), 0.05 + rnd() * 0.25, 0.6);  // the planks answer
    return space(x, 0.35, 0.35);
  },
  crash: () => {
    const x = buf(2.6);
    mixIn(x, thump(88, 30, 0.34), 0, 1.6);
    mixIn(x, shape(filter(hiss(1.8), 'low', (t) => 900 - 380 * Math.min(1, t)), hit(0.01, 0.42)), 0, 1.7);
    for (let i = 0; i < 44; i++) { const t = Math.pow(rnd(), 1.5) * 1.9; mixIn(x, gain(thump(90 + rnd() * 260, 45 + rnd() * 60, 0.02 + rnd() * 0.05), 1), t, (1 - t * 0.42) * (0.25 + rnd() * 0.6)); }
    return space(x, 0.35, 0.45);
  },
  // the engines burn: a deep breath of the flame and cracking beams
  blaze: () => {
    const x = buf(2.4);
    mixIn(x, shape(filter(hiss(2.2), 'low', (t) => 520 + 160 * Math.sin(t * 5)), hit(0.25, 0.8)), 0, 1.1);
    for (let i = 0; i < 34; i++) { const t = rnd() * 1.9; mixIn(x, gain(thump(700 + rnd() * 1900, 300 + rnd() * 300, 0.004 + rnd() * 0.012), 1), t, 0.15 + rnd() * 0.5); }
    return space(x, 0.2, 0.25);
  },
};
const LOOPS = new Set(['wind', 'march', 'hooves', 'melee']);
const LEVEL = { click: 0.35, pick: 0.35, order: 0.5, refuse: 0.5, wind: 0.3, march: 0.55, hooves: 0.5, melee: 0.6, impact: 0.9, volley: 0.5, arrows_hit: 0.5, ram: 0.85, crash: 0.95, blaze: 0.5 };

function wav(x) {
  const b = Buffer.alloc(44 + x.length * 2);
  b.write('RIFF', 0); b.writeUInt32LE(36 + x.length * 2, 4); b.write('WAVEfmt ', 8); b.writeUInt32LE(16, 16); b.writeUInt16LE(1, 20); b.writeUInt16LE(1, 22);
  b.writeUInt32LE(RATE, 24); b.writeUInt32LE(RATE * 2, 28); b.writeUInt16LE(2, 32); b.writeUInt16LE(16, 34); b.write('data', 36); b.writeUInt32LE(x.length * 2, 40);
  for (let i = 0; i < x.length; i++) b.writeInt16LE(Math.round(clamp(x[i], -1, 1) * 32767), 44 + i * 2);
  return b;
}

function main() {
  const at = process.argv.indexOf('--wav');
  const dir = at > 0 ? path.resolve(process.argv[at + 1]) : fs.mkdtempSync(path.join(os.tmpdir(), 'imperium_audio_'));
  fs.mkdirSync(dir, { recursive: true });
  fs.mkdirSync(OUT, { recursive: true });
  let total = 0, n = 0, go = '';
  for (const [name, make] of Object.entries(SOUNDS)) {
    go += `embedded_components {\n  id: "${name}"\n  type: "sound"\n  data: "sound: \\"/assets/sounds/${name}.ogg\\"\\n"\n  "looping: ${LOOPS.has(name) ? 1 : 0}\\n"\n  "group: \\"${LOOPS.has(name) ? 'field' : 'effects'}\\"\\n"\n  "gain: 1.0\\n"\n  ""\n}\n`;
    if (RECORDED.has(name)) {
      console.log(`${name.padEnd(12)} recorded sample, kept`);
      continue;
    }
    reseed(1000 + ++n * 77);
    let x = make();
    const mean = x.reduce((s, v) => s + v, 0) / x.length;
    let top = 0;
    for (const v of x) top = Math.max(top, Math.abs(v - mean));
    // soft knee: single peaks must not make everything else quiet
    x = x.map((v) => Math.tanh((v - mean) / top * 1.7) / Math.tanh(1.7) * (LEVEL[name] || 0.7));
    if (!LOOPS.has(name)) x = x.map((v, i) => v * clamp((x.length - i) / (0.02 * RATE), 0, 1));
    const file = path.join(dir, `${name}.wav`), ogg = path.join(OUT, `${name}.ogg`);
    fs.writeFileSync(file, wav(x));
    const r = spawnSync('ffmpeg', ['-v', 'error', '-y', '-i', file, '-c:a', 'libvorbis', '-q:a', '2', '-map_metadata', '-1', '-fflags', '+bitexact', '-flags:a', '+bitexact', '-serial_offset', '7', ogg]);
    if (r.status !== 0) throw new Error('ffmpeg: ' + (r.error || r.stderr));
    const rms = Math.sqrt(x.reduce((s, v) => s + v * v, 0) / x.length), size = fs.statSync(ogg).size;
    total += size;
    console.log(`${name.padEnd(12)} ${(x.length / RATE).toFixed(2)} s  rms ${(20 * Math.log10(rms)).toFixed(1)} dB  ${(size / 1024).toFixed(1)} KB`);
    if (at < 0) fs.unlinkSync(file);
  }
  if (at < 0) fs.rmdirSync(dir);
  fs.writeFileSync(path.join(CLIENT, 'main', 'sounds.go'), go);
  console.log(`${n} synthesized, ${RECORDED.size} recorded kept, ${(total / 1024).toFixed(0)} KB synthesized`);
}
main();
