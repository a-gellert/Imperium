// Recorded battle sounds, cut and mixed from CC0 recordings on Freesound (see SAMPLES.md for credits).
//   node tools/audio/build_samples.js [--out <dir>] [--only name,name]
// Downloads the sources (HQ previews) into out/samples_cache, cuts them at the times below, makes the
// loops seamless and writes clients/defold/assets/sounds/*.ogg. Needs ffmpeg in PATH (or FFMPEG=path).
// The names here are skipped by gen_audio.js, which keeps the rest of the sounds synthetic and keeps
// main/sounds.go complete. Every number below is in seconds; levels are dBFS of the final OGG.
'use strict';
const fs = require('fs'), path = require('path'), os = require('os'), { execFileSync } = require('child_process');

const ROOT = path.resolve(__dirname, '..', '..'), CLIENT = path.join(ROOT, 'clients', 'defold');
const OUT = path.join(CLIENT, 'assets', 'sounds');
const CACHE = path.join(ROOT, 'out', 'samples_cache');
const FFMPEG = process.env.FFMPEG || 'ffmpeg';
const RATE = 22050;

// ------------------------------------------------------------------ sources (Freesound, all CC0)
const SOURCES = {
  '611765': { url: 'https://cdn.freesound.org/previews/611/611765_13131817-hq.mp3' }, // Swords Clashing
  '364530': { url: 'https://cdn.freesound.org/previews/364/364530_3908740-hq.mp3' },  // Swords Clash - High Quality #2
  '636103': { url: 'https://cdn.freesound.org/previews/636/636103_11705708-hq.mp3' }, // SHIELDHIT1
  '588278': { url: 'https://cdn.freesound.org/previews/588/588278_6461270-hq.mp3' },  // heavy sword against sword or shield
  '490769': { url: 'https://cdn.freesound.org/previews/490/490769_5438372-hq.mp3' },  // Punch 2 - Heavy
  '879268': { url: 'https://cdn.freesound.org/previews/879/879268_19512113-hq.mp3' }, // Heavy Slam Impact
  '376646': { url: 'https://cdn.freesound.org/previews/376/376646_6972943-hq.mp3' },  // Vikings in battle
  '764049': { url: 'https://cdn.freesound.org/previews/764/764049_11744683-hq.mp3' }, // Crowd Yells Charge
  '491405': { url: 'https://cdn.freesound.org/previews/491/491405_9616576-hq.mp3' },  // Crowd in panic
  '539956': { url: 'https://cdn.freesound.org/previews/539/539956_4366671-hq.mp3' },  // war horn
  '392180': { url: 'https://cdn.freesound.org/previews/392/392180_4478330-hq.mp3' },  // Battle_horn_1
  '474121': { url: 'https://cdn.freesound.org/previews/474/474121_9264063-hq.mp3' },  // volley of arrows01
  '205938': { url: 'https://cdn.freesound.org/previews/205/205938_3842302-hq.mp3' },  // Arrow Impact
  '708223': { url: 'https://cdn.freesound.org/previews/708/708223_14777969-hq.mp3' }, // Arrow_Hit_1
  '410751': { url: 'https://cdn.freesound.org/previews/410/410751_182472-hq.mp3' },   // Arrow strike
  '534956': { url: 'https://cdn.freesound.org/previews/534/534956_579267-hq.mp3' },   // ARROW_WOOD_IMPACT
  '521552': { url: 'https://cdn.freesound.org/previews/521/521552_11543986-hq.mp3' }, // Arrow Impact
  '675827': { url: 'https://cdn.freesound.org/previews/675/675827_2524442-hq.mp3' },  // Battering ram an large heavy door
  '675899': { url: 'https://cdn.freesound.org/previews/675/675899_2524442-hq.mp3' },  // Wall falls down from fire damage
  '249418': { url: 'https://cdn.freesound.org/previews/249/249418_4373553-hq.mp3' },  // Fire Burning Loop
  '650574': { url: 'https://cdn.freesound.org/previews/650/650574_9782868-hq.mp3' },  // fire crackling loop
  '553733': { url: 'https://cdn.freesound.org/previews/553/553733_4905159-hq.mp3' },  // wind open field
  '675075': { url: 'https://cdn.freesound.org/previews/675/675075_2524442-hq.mp3' },  // Marching slowly with cityscape reverb; loop
  '274898': { url: 'https://cdn.freesound.org/previews/274/274898_4869300-hq.mp3' },  // Galloping Horse (loop)
  '803823': { url: 'https://cdn.freesound.org/previews/803/803823_5941961-hq.mp3' },  // French horn and Timpani Fanfare short
  '704440': { url: 'https://cdn.freesound.org/previews/704/704440_3121495-hq.mp3' },  // Viking Horn in D
};

// ------------------------------------------------------------------ recipes
// layers: { id, from, to, at (default 0), gain (default 1), speed (default 1) }
// loop: crossfade in seconds, wrapping the tail into the head (the result is shorter by that much)
// fadeIn/fadeOut: seconds at the ends of the mixed sound; trim: final length in seconds
// rms + peak: target loudness; soft limiting lifts the body when the crest factor is high
const RECIPES = {
  // steel on steel: three different blows
  clash1: { layers: [{ id: '611765', from: 0.09, to: 0.72 }], fadeOut: 0.05, peak: -3.0 },
  clash2: { layers: [{ id: '364530', from: 0.00, to: 0.80 }], fadeOut: 0.06, peak: -3.0 },
  clash3: { layers: [{ id: '611765', from: 6.24, to: 6.98 }], fadeOut: 0.05, peak: -3.0 },

  // a charge comes home: shield hit + sword on shield + the deep weight of bodies and armour
  impact: {
    layers: [
      { id: '588278', from: 6.48, to: 7.80, gain: 0.35 },
      { id: '636103', from: 0.00, to: 1.35, gain: 0.70 },
      { id: '490769', from: 0.00, to: 0.27, gain: 0.30 },
      { id: '879268', from: 0.00, to: 0.80, gain: 0.30 },
      { id: '675827', from: 3.90, to: 5.25, gain: 1.40 },
    ],
    trim: 1.45, fadeOut: 0.30, rms: -16.0, peak: -2.5,
  },

  // the din of the melee: swords, shields and voices, looped
  melee: { layers: [{ id: '376646', from: 76.37, to: 82.02 }], loop: 0.45, rms: -15.2, peak: -2.5 },

  // men yell as the lines meet; the crowd cries out in panic when a regiment breaks
  cry_charge: { layers: [{ id: '764049', from: 0.42, to: 2.38 }], fadeIn: 0.12, fadeOut: 0.55, rms: -14.9, peak: -1.5 },
  cry_rout: { layers: [{ id: '491405', from: 0.10, to: 2.06 }], fadeIn: 0.06, fadeOut: 0.50, rms: -15.4, peak: -1.5 },

  // the signals: a rising war horn to open the battle, a lower and slower one when our men run
  horn_attack: { layers: [{ id: '539956', from: 0.05, to: 3.85 }], fadeIn: 0.01, fadeOut: 0.55, rms: -14.0, peak: -2.0 },
  horn_rout: { layers: [{ id: '392180', from: 0.12, to: 2.35, speed: 0.86 }], fadeIn: 0.02, fadeOut: 0.50, rms: -14.3, peak: -2.0 },

  // bows loose a volley; arrows hit shields, wood and earth
  volley: { layers: [{ id: '474121', from: 0.68, to: 2.02 }], fadeIn: 0.01, fadeOut: 0.25, rms: -17.7, peak: -3.0 },
  arrows_hit: {
    layers: [
      { id: '205938', from: 0.00, to: 0.55, at: 0.00, gain: 1.0 },
      { id: '708223', from: 0.38, to: 0.85, at: 0.17, gain: 0.9 },
      { id: '410751', from: 0.16, to: 0.75, at: 0.30, gain: 0.55 },
      { id: '534956', from: 0.02, to: 0.42, at: 0.47, gain: 1.0 },
      { id: '521552', from: 0.00, to: 0.26, at: 0.60, gain: 0.9 },
    ],
    trim: 0.86, fadeOut: 0.10, rms: -18.2, peak: -3.0,
  },

  // the ram on a gate, and a wall coming down
  ram: { layers: [{ id: '675827', from: 3.90, to: 5.25 }], fadeIn: 0.005, fadeOut: 0.45, rms: -13.8, peak: -2.0 },
  crash: { layers: [{ id: '675899', from: 2.85, to: 5.95 }], fadeIn: 0.01, fadeOut: 0.75, rms: -14.2, peak: -1.0 },

  // burning engines: a body of flame with the crackle on top
  blaze: {
    layers: [
      { id: '249418', from: 1.95, to: 4.60, gain: 1.0 },
      { id: '650574', from: 0.20, to: 2.85, gain: 4.0 },
    ],
    fadeIn: 0.12, fadeOut: 1.0, rms: -19.1, peak: -4.0,
  },

  // the field loops: wind, a marching squad, galloping horse
  wind: { layers: [{ id: '553733', from: 60.00, to: 68.50 }], loop: 1.5, rms: -18.9, peak: -5.5 },
  march: { layers: [{ id: '675075', from: 3.00, to: 5.40 }], loop: 0.05, rms: -16.0, peak: -3.0 },
  hooves: { layers: [{ id: '274898', from: 1.35, to: 3.80 }], loop: 0.60, rms: -17.8, peak: -4.0 },

  // the end of the day: a horn and timpani for victory, a slow low horn for defeat
  victory: { layers: [{ id: '803823', from: 0.00, to: 4.25 }], fadeIn: 0.005, fadeOut: 0.55, rms: -15.6, peak: -2.0 },
  defeat: { layers: [{ id: '704440', from: 2.20, to: 5.00, speed: 0.78 }], fadeIn: 0.10, fadeOut: 1.10, rms: -14.5, peak: -2.0 },
};

// ------------------------------------------------------------------ small tools
function fetchSource(id) {
  if (!SOURCES[id]) throw new Error(`unknown source ${id}`);
  const file = path.join(CACHE, `${id}.mp3`);
  if (fs.existsSync(file) && fs.statSync(file).size > 1000) return Promise.resolve(file);
  fs.mkdirSync(CACHE, { recursive: true });
  return fetch(SOURCES[id].url).then((r) => {
    if (!r.ok) throw new Error(`download ${id}: HTTP ${r.status}`);
    return r.arrayBuffer().then((b) => { fs.writeFileSync(file, Buffer.from(b)); return file; });
  });
}

function decode(file) {
  const out = execFileSync(FFMPEG, ['-v', 'error', '-i', file, '-f', 'f32le', '-ac', '1', '-ar', String(RATE), '-'],
    { maxBuffer: 1 << 30 });
  const bytes = new Uint8Array(out);          // copy: stdout buffers are not guaranteed to be aligned
  return new Float32Array(bytes.buffer);
}

function cut(x, from, to, speed = 1) {
  const a = Math.max(0, Math.round(from * RATE)), b = Math.min(x.length, Math.round(to * RATE));
  const seg = x.subarray(a, b);
  if (speed === 1) return seg.slice();
  const n = Math.max(0, Math.floor(seg.length / speed)), y = new Float32Array(n);
  for (let i = 0; i < n; i++) {
    const p = i * speed, k = Math.floor(p), f = p - k, v0 = seg[k] || 0, v1 = k + 1 < seg.length ? seg[k + 1] : 0;
    y[i] = v0 * (1 - f) + v1 * f;
  }
  return y;
}

function fades(x, fin = 0, fout = 0) {
  const n = x.length, y = x.slice();
  const ni = Math.min(n, Math.round(fin * RATE)), no = Math.min(n, Math.round(fout * RATE));
  for (let i = 0; i < ni; i++) { const k = Math.sin(i / ni * Math.PI / 2); y[i] *= k * k; }
  for (let i = 0; i < no; i++) { const k = Math.sin(i / no * Math.PI / 2); y[n - 1 - i] *= k * k; }
  return y;
}

function mix(layers, len) {
  const out = new Float32Array(len);
  for (const l of layers) {
    const at = Math.round((l.at || 0) * RATE), g = l.gain == null ? 1 : l.gain;
    for (let i = 0; i < l.x.length; i++) { const k = at + i; if (k >= 0 && k < len) out[k] += l.x[i] * g; }
  }
  return out;
}

function loopify(x, fade) {
  const n = Math.round(fade * RATE), len = x.length - n;
  if (n <= 0 || n * 2 >= x.length) throw new Error('bad loop fade');
  const out = x.slice(0, len);
  for (let i = 0; i < n; i++) {
    const k = i / n;
    out[i] = x[i] * Math.sqrt(k) + x[len + i] * Math.sqrt(1 - k);
  }
  return out;
}

// Sets the peak to `peak` dBFS; if `rms` is given, a tanh soft knee lifts the body until the RMS reaches it
// (when the natural crest factor already gives that RMS, no knee is needed).
function normalize(x, o) {
  const n = x.length;
  let top = 0;
  for (let i = 0; i < n; i++) { const v = Math.abs(x[i]); if (v > top) top = v; }
  if (!top) return x;
  const P = Math.pow(10, (o.peak == null ? 0 : o.peak) / 20);
  const u = new Float32Array(n);
  for (let i = 0; i < n; i++) u[i] = x[i] / top;
  let k = 1e-4;
  if (o.rms != null) {
    const R = Math.pow(10, o.rms / 20), want = R / P;
    const rmsOf = (kk) => {
      const tk = Math.tanh(kk); let s = 0;
      for (let i = 0; i < n; i++) { const t = Math.tanh(kk * u[i]) / tk; s += t * t; }
      return Math.sqrt(s / n);
    };
    if (rmsOf(k) > want) {
      // already crestier than the peak cap allows: lower the whole sound to the RMS target
      const y0 = new Float32Array(n), g = R / Math.sqrt(u.reduce((s, v) => s + v * v, 0) / n);
      for (let i = 0; i < n; i++) y0[i] = u[i] * g;
      return y0;
    }
    // A deep knee flattens the peaks into a square wave and Vorbis then rings on it, so the drive stays mild.
    let lo = k, hi = 2.5;
    for (let it = 0; it < 32; it++) {
      const mid = (lo + hi) / 2;
      if (rmsOf(mid) < want) lo = mid; else hi = mid;
    }
    k = (lo + hi) / 2;
  }
  const tk = Math.tanh(k), scale = P / tk, y = new Float32Array(n);
  for (let i = 0; i < n; i++) y[i] = tk ? Math.tanh(k * u[i]) * scale : u[i] * P;
  return y;
}

function wav(x) {
  const b = Buffer.alloc(44 + x.length * 2);
  b.write('RIFF', 0); b.writeUInt32LE(36 + x.length * 2, 4); b.write('WAVEfmt ', 8); b.writeUInt32LE(16, 16);
  b.writeUInt16LE(1, 20); b.writeUInt16LE(1, 22); b.writeUInt32LE(RATE, 24); b.writeUInt32LE(RATE * 2, 28);
  b.writeUInt16LE(2, 32); b.writeUInt16LE(16, 34); b.write('data', 36); b.writeUInt32LE(x.length * 2, 40);
  for (let i = 0; i < x.length; i++) b.writeInt16LE(Math.round(Math.max(-1, Math.min(1, x[i])) * 32767), 44 + i * 2);
  return b;
}

function encode(x, ogg, dir) {
  const tmp = path.join(dir, path.basename(ogg, '.ogg') + '.wav');
  fs.writeFileSync(tmp, wav(x));
  try {
    execFileSync(FFMPEG, ['-v', 'error', '-y', '-i', tmp, '-ar', String(RATE), '-ac', '1', '-c:a', 'libvorbis',
      '-q:a', '4', '-map_metadata', '-1', '-fflags', '+bitexact', '-flags:a', '+bitexact', '-serial_offset', '7', ogg],
      { stdio: ['ignore', 'ignore', 'inherit'] });
  } finally {
    fs.unlinkSync(tmp);
  }
}

// ------------------------------------------------------------------ build
async function main() {
  const at = process.argv.indexOf('--out');
  const dir = at > 0 ? path.resolve(process.argv[at + 1]) : OUT;
  const onlyAt = process.argv.indexOf('--only');
  const only = onlyAt > 0 ? new Set(process.argv[onlyAt + 1].split(',')) : null;
  fs.mkdirSync(dir, { recursive: true });
  const names = Object.keys(RECIPES).filter((n) => !only || only.has(n));
  const ids = new Set();
  for (const n of names) for (const l of RECIPES[n].layers) ids.add(l.id);
  const files = {};
  for (const id of ids) files[id] = await fetchSource(id);
  const decoded = {};
  for (const id of ids) decoded[id] = decode(files[id]);

  let total = 0;
  for (const name of names) {
    const r = RECIPES[name];
    let layers = r.layers.map((l) => ({ ...l, x: cut(decoded[l.id], l.from, l.to, l.speed || 1) }));
    let len = Math.max(...layers.map((l) => Math.round((l.at || 0) * RATE) + l.x.length));
    if (r.trim) len = Math.min(len, Math.round(r.trim * RATE));
    let x = mix(layers, len);
    if (r.loop) x = loopify(x, r.loop);
    else x = fades(x, r.fadeIn || 0, r.fadeOut || 0);
    x = normalize(x, r);
    const ogg = path.join(dir, `${name}.ogg`);
    encode(x, ogg, os.tmpdir());
    let sq = 0, pk = 0;
    for (let i = 0; i < x.length; i++) { sq += x[i] * x[i]; if (Math.abs(x[i]) > pk) pk = Math.abs(x[i]); }
    const rms = Math.sqrt(sq / x.length);
    const size = fs.statSync(ogg).size;
    total += size;
    console.log(`${name.padEnd(12)} ${(x.length / RATE).toFixed(2)} s  rms ${(20 * Math.log10(rms)).toFixed(1)} dB  pk ${(20 * Math.log10(pk)).toFixed(1)} dB  ${(size / 1024).toFixed(1)} KB`);
  }
  console.log(`${names.length} recorded sounds, ${(total / 1024).toFixed(0)} KB`);
}

if (require.main === module) {
  main().catch((e) => { console.error(e.message || e); process.exit(1); });
}
module.exports = { RECIPES, SOURCES };
