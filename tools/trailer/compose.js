#!/usr/bin/env node
// Puts the trailer together: clips of capture.js, figures of vases_hd.js, titles of compose.html and the sound of audio.js.
//   node tools/trailer/compose.js [--take=out/trailer/take2] [--out=google_play_2026_12/trailer_en.mp4] [--fps=30] [--at=1,5.2,27]   (only these moments, as pictures)
'use strict';
const fs = require('fs'), path = require('path'), http = require('http');
const { spawn } = require('child_process');
const ROOT = path.resolve(__dirname, '..', '..'), flag = (n, d) => { const a = process.argv.find((x) => x.startsWith(`--${n}=`)); return a ? a.slice(n.length + 3) : d; };
const TAKE = path.resolve(ROOT, flag('take', 'out/trailer/take2')), OUT = path.resolve(ROOT, flag('out', 'google_play_2026_12/trailer_en.mp4')), FPS = Number(flag('fps', 30)), AT = flag('at', ''), LEN = 30;
const BROWSER = process.env.SMOKE_BROWSER || ['C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe', 'C:/Program Files/Google/Chrome/Application/chrome.exe'].find((p) => fs.existsSync(p));
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
(async () => {
  let ff; const shots = path.join(ROOT, 'out/trailer/check'); fs.mkdirSync(shots, { recursive: true }); fs.mkdirSync(path.dirname(OUT), { recursive: true });
  if (!AT) ff = spawn('ffmpeg', ['-y', '-v', 'error', '-f', 'image2pipe', '-c:v', 'mjpeg', '-framerate', String(FPS), '-i', '-', '-i', path.join(ROOT, 'out/trailer/audio.wav'), '-t', String(LEN),
    '-vf', 'scale=in_range=full:out_range=tv,format=yuv420p', '-c:v', 'libx264', '-preset', 'medium', '-crf', '17', '-profile:v', 'high', '-color_primaries', 'bt709', '-color_trc', 'bt709', '-colorspace', 'bt709', '-color_range', 'tv',
    '-c:a', 'aac', '-b:a', '256k', '-movflags', '+faststart', OUT], { stdio: ['pipe', 'inherit', 'inherit'] });
  const files = { '/font/Cinzel.ttf': path.join(__dirname, 'fonts/Cinzel.ttf'), '/emblem.png': path.join(ROOT, 'tools/screenshots/assets/emblem_rome_512.png'), '/': path.join(__dirname, 'compose.html') };
  const srv = http.createServer((q, r) => {
    const url = decodeURIComponent(q.url);
    if (url.startsWith('/out/')) { const p = []; q.on('data', (d) => p.push(d)).on('end', () => { const b = Buffer.concat(p); if (ff) { if (ff.stdin.write(b)) r.end('ok'); else ff.stdin.once('drain', () => r.end('ok')); } else { fs.writeFileSync(path.join(shots, `f_${String(url.slice(5)).padStart(4, '0')}.jpg`), b); r.end('ok'); } }); return; }
    if (url === '/list') { const o = {}, d = path.join(TAKE, 'clips'); for (const n of fs.readdirSync(d)) o[n] = fs.readdirSync(path.join(d, n)).length; r.end(JSON.stringify(o)); return; }
    const f = files[url] || (url.startsWith('/clip/') ? path.join(TAKE, 'clips', url.slice(6)) : url.startsWith('/art/') ? path.join(ROOT, 'out/trailer/art', url.slice(5)) : null);
    if (!f || !fs.existsSync(f)) { r.writeHead(404); r.end(); return; }
    r.writeHead(200, { 'Content-Type': f.endsWith('.html') ? 'text/html' : 'application/octet-stream' }); fs.createReadStream(f).pipe(r);
  });
  const port = 8900 + Math.floor(Math.random() * 90), dbg = port + 700; await new Promise((r) => srv.listen(port, '127.0.0.1', r));
  const prof = path.join(ROOT, 'out/trailer/_prof_c' + port);
  const proc = spawn(BROWSER, ['--headless=new', '--use-angle=d3d11', '--ignore-gpu-blocklist', `--remote-debugging-port=${dbg}`, '--window-size=1920,1080', `--user-data-dir=${prof}`, '--no-first-run', '--no-default-browser-check', `http://127.0.0.1:${port}/`], { stdio: 'ignore' });
  let page; for (let i = 0; i < 80 && !page; i++) { await sleep(150); try { page = (await (await fetch(`http://127.0.0.1:${dbg}/json`)).json()).find((t) => t.type === 'page'); } catch {} }
  const ws = new WebSocket(page.webSocketDebuggerUrl); await new Promise((r) => ws.addEventListener('open', r));
  let id = 0; const wait = new Map(); ws.addEventListener('message', (e) => { const d = JSON.parse(e.data); if (d.id) { wait.get(d.id)(d.result || {}); wait.delete(d.id); } });
  const js = (e) => new Promise((r) => { wait.set(++id, r); ws.send(JSON.stringify({ id, method: 'Runtime.evaluate', params: { expression: e, awaitPromise: true, returnByValue: true } })); }).then((r) => { if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception?.description || r.exceptionDetails.text); return r.result?.value; });
  const t0 = Date.now();
  try {
    await sleep(400); console.log('pictures:', await js('prepare()'));
    const list = AT ? AT.split(',').map((s) => Math.round(s * FPS)) : Array.from({ length: LEN * FPS }, (_, i) => i);
    for (let i = 0; i < list.length; i += 30) await js(`(async()=>{for(const n of ${JSON.stringify(list.slice(i, i + 30))})await frame(n,${FPS})})()`);
    console.log(list.length, 'frames in', ((Date.now() - t0) / 1000).toFixed(0), 's');
  } finally {
    ws.close(); spawn('taskkill', ['/pid', String(proc.pid), '/T', '/F'], { stdio: 'ignore' }); srv.close(); srv.closeAllConnections?.();
    if (ff) { ff.stdin.end(); await new Promise((r) => ff.on('close', r)); }
    await sleep(500); try { fs.rmSync(prof, { recursive: true, force: true }); } catch {}
  }
  process.exit(0);
})().catch((e) => { console.error(e); process.exit(1); });
