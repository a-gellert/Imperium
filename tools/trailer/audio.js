// Саундтрек трейлера: node tools/trailer/audio.js -> out/trailer/audio.wav (48 кГц, стерео, ровно 30 с).
const { execFileSync } = require('child_process');
const path = require('path');
const root = path.resolve(__dirname, '../..');
const snd = n => path.join(root, 'clients/defold/assets/sounds', n + '.ogg');
const out = path.join(root, 'out/trailer/audio.wav');
const MASTER = -4.3; // дБ перед лимитером

const inputs = [], chains = [], labels = [];
const fmt = 'aresample=48000,aformat=sample_fmts=fltp:channel_layouts=stereo';
function add(src, at, db, extra = '') {
  const i = inputs.length, l = `a${i}`;
  inputs.push(src);
  chains.push(`[${i}:a]${fmt},${extra}volume=${db}dB,adelay=${Math.round(at * 1000)}:all=1[${l}]`);
  labels.push(`[${l}]`);
}
const file = f => ['-i', f];
const gen = g => ['-f', 'lavfi', '-i', g];
const fx = (name, at, db, len) =>
  add(file(snd(name)), at, db + (at >= 6 && at < 24.8 ? 3 : 0), len ? `atrim=0:${len},afade=t=out:st=${(len - 0.25).toFixed(2)}:d=0.25,` : '');
// бум: синус 95 -> 32 Гц с экспоненциальным затуханием и коротким шумовым ударом
function boom(at, db, tau = 0.45, len = 1.7, echo = 'aecho=0.8:0.6:90|170:0.3|0.18,') {
  const e = `(0.85*sin(2*PI*(32*t+15.75*(1-exp(-t/0.25))))*exp(-t/${tau})+0.35*(2*random(0)-1)*exp(-t/0.035))*min(1\\,t/0.004)`;
  add(gen(`aevalsrc=exprs='${e}':s=48000:d=${len}`), at, db, `${echo}afade=t=out:st=${len - 0.3}:d=0.3,`);
}

// музыка с 3.50
add(file(path.join(__dirname, 'unexplored_tad_cc0.mp3')), 3.5, 0, 'atrim=0:26.5,afade=t=in:d=0.3,');

// вступление
add(file(snd('wind')), 0, -10, 'atrim=0:6.6,afade=t=in:d=0.8,afade=t=out:st=5.4:d=1.2,');
boom(0.82, -11); boom(2.16, -8.5); boom(3.49, -6.5); boom(4.83, -4.5);
add(gen('anoisesrc=color=pink:r=48000:d=1.26:a=0.8:seed=7'), 4.9, -7,
  "highpass=f=400,lowpass=f=7000,volume='pow(t/1.26\\,2.5)':eval=frame,afade=t=out:st=1.21:d=0.05,");

// основная часть
boom(6.16, -1, 0.6, 2.4);      fx('horn_attack', 6.16, -7);  fx('march', 6.3, -7, 2.5);
boom(8.83, -5);                fx('volley', 9.0, -5);        fx('volley', 9.7, -5);
fx('arrows_hit', 10.0, -5);    fx('arrows_hit', 10.6, -5);
boom(11.5, -5);                fx('cry_charge', 11.4, -7);   fx('melee', 11.5, -8, 2.6);
fx('clash1', 11.9, -6);        fx('clash2', 12.5, -6);       fx('clash3', 13.1, -6);
boom(14.16, -5);               fx('ram', 14.4, -8);          fx('ram', 15.4, -8);      fx('crash', 16.5, -8, 2.2);
boom(16.83, -5);               fx('blaze', 16.9, -5, 2.5);   fx('volley', 17.5, -5);
fx('impact', 19.5, -8, 0.85);  fx('impact', 20.39, -7, 0.85); fx('impact', 21.28, -6, 0.85);
boom(22.17, -4);               fx('hooves', 22.2, -5);       fx('hooves', 23.8, -5, 1.0); fx('cry_charge', 22.4, -7);
fx('clash1', 24.84, -8);       fx('impact', 25.17, -8, 0.6); fx('clash2', 25.5, -4);
fx('impact', 25.5, -8, 0.6);   fx('clash3', 25.83, -2);      fx('impact', 25.83, -5, 0.5);

// финал
boom(26.15, 1, 1.1, 3.85, 'aecho=0.8:0.7:120|260|430:0.4|0.25|0.15,');
fx('victory', 26.4, -15);

const graph = chains.join(';') + `;${labels.join('')}amix=inputs=${labels.length}:normalize=0:duration=longest,` +
  `volume=${MASTER}dB,aresample=192000,alimiter=limit=-1.6dB:attack=5:release=80:level=false:latency=true,aresample=48000,` +
  `apad,atrim=end_sample=1440000,afade=t=out:st=29.2:d=0.8[out]`;
execFileSync('ffmpeg', ['-hide_banner', '-loglevel', 'error', '-y', ...inputs.flat(),
  '-filter_complex', graph, '-map', '[out]', '-ar', '48000', '-c:a', 'pcm_s16le', out], { stdio: 'inherit' });
console.log(out);
