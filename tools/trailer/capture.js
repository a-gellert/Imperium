#!/usr/bin/env node
// Records clips and stills for the trailer and the store page from the web build in a headless browser.
// The clock of the page is replaced by a virtual one while a clip is written: every frame is exactly 1/30 s of the
// game, however long it takes to draw, so the picture never stutters.
//   node tools/trailer/capture.js [--only=battle,storm] [--out=out/trailer] [--dpr=2]
// Steps: those of tools/smoke/web_smoke.js that are needed here (coordinates of a 1280x720 screen) and
//   clip:<name>,<seconds>,<x>,<y>,<w>[,<x2>,<y2>,<w2>]   16:9 window of the screen, moving to the second one
//   still:<name>[,<x>,<y>,<w>]   skip:<seconds> (game time, as fast as it can be drawn)
'use strict';
const fs = require('fs'), path = require('path'), http = require('http');
const { spawn } = require('child_process');
const ROOT = path.resolve(__dirname, '..', '..');
const flag = (n, d) => { const a = process.argv.find((x) => x.startsWith(`--${n}=`)); return a ? a.slice(n.length + 3) : d; };
const OUT = path.resolve(ROOT, flag('out', 'out/trailer')), BUNDLE = path.join(ROOT, 'out/defold-web/Imperium'), DPR = Number(flag('dpr', 2));
const BROWSER = process.env.SMOKE_BROWSER || ['C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe', 'C:/Program Files/Google/Chrome/Application/chrome.exe'].find((p) => fs.existsSync(p));
const SCENES = require('./scenes.js');
const MIME = { '.html': 'text/html', '.js': 'application/javascript', '.wasm': 'application/wasm', '.css': 'text/css', '.png': 'image/png', '.json': 'application/json' };
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

const HOOK = `(() => {
  const realNow = performance.now.bind(performance), realDate = Date.now, realRaf = window.requestAnimationFrame.bind(window);
  let virtual = false, off = 0, t = 0, queue = [], id = 0;
  performance.now = () => virtual ? t : realNow() + off;
  const d0 = realDate() - realNow();
  Date.now = () => Math.round(d0 + performance.now());
  window.requestAnimationFrame = (f) => { queue.push(f); if (!virtual) realRaf(run); return ++id; };
  const run = () => { const q = queue; queue = []; const now = performance.now(); for (const f of q) f(now); };
  window.__rec = {
    on() { if (!virtual) { t = performance.now(); virtual = true; } },
    off() { if (virtual) { off = t - realNow(); virtual = false; realRaf(run); } },
    async skip(sec) { this.on(); for (let i = 0; i < sec * 10; i++) { t += 100; run(); if (i % 10 === 9) await new Promise((r) => setTimeout(r, 0)); } this.off(); },
    async clip(name, sec, a, b, dpr, png) {
      const src = document.querySelector('canvas'), c = document.createElement('canvas'); c.width = 1920; c.height = 1080;
      const g = c.getContext('2d', { alpha: false }); g.imageSmoothingQuality = 'high';
      const n = Math.max(1, Math.round(sec * 30)), jobs = [];
      this.on();
      for (let i = 0; i < n; i++) {
        t += 1000 / 30; run();
        const k = n > 1 ? i / (n - 1) : 0, m = a.map((v, j) => (v + (b[j] - v) * k) * src.width / 1280);
        g.drawImage(src, m[0], m[1], m[2], m[2] * 9 / 16, 0, 0, 1920, 1080);
        const blob = await new Promise((r) => c.toBlob(r, png ? 'image/png' : 'image/jpeg', 0.94));
        jobs.push(fetch('/__frame/' + name + '/' + String(i).padStart(4, '0'), { method: 'POST', body: blob }));
        if (jobs.length > 6) await jobs.shift();
      }
      await Promise.all(jobs); this.off(); return n + ' frames, canvas ' + src.width + 'x' + src.height;
    },
  };
})();`;

async function scene(name, def) {
  const port = 8300 + Math.floor(Math.random() * 300), dbg = port + 1000;
  const srv = http.createServer((q, r) => {
    const url = decodeURIComponent(q.url.split('?')[0]);
    if (url.startsWith('/__frame/')) {
      const [, , clip, n] = url.split('/'), parts = [];
      q.on('data', (d) => parts.push(d)).on('end', () => {
        const still = clip.startsWith('still-');
        const file = still ? path.join(OUT, 'stills', clip.slice(6) + '.png') : path.join(OUT, 'clips', clip, n + '.jpg');
        fs.mkdirSync(path.dirname(file), { recursive: true }); fs.writeFileSync(file, Buffer.concat(parts)); r.end('ok');
      });
      return;
    }
    if (url === '/' || url === '/index.html') {
      let html = fs.readFileSync(path.join(BUNDLE, 'index.html'), 'utf8');
      html = html.replace('<head>', `<head><script>${HOOK}\nwindow.IMPERIUM_SEED='${def.seed}';Object.defineProperty(navigator,'language',{get:()=>'en'});Object.defineProperty(navigator,'languages',{get:()=>['en']});</script>`);
      html = html.replace(/(<script id=["']engine-setup["'][^>]*>)/, `$1\nCUSTOM_PARAMETERS["engine_arguments"] = ["--config=potato_war.lang=en"];`);
      r.writeHead(200, { 'Content-Type': 'text/html' }); r.end(html); return;
    }
    const fp = path.join(BUNDLE, url);
    if (!fp.startsWith(BUNDLE) || !fs.existsSync(fp)) { r.writeHead(404); r.end(); return; }
    r.writeHead(200, { 'Content-Type': MIME[path.extname(fp)] || 'application/octet-stream' }); fs.createReadStream(fp).pipe(r);
  });
  await new Promise((r) => srv.listen(port, '127.0.0.1', r));
  const prof = path.join(OUT, '_prof_' + port);
  const proc = spawn(BROWSER, ['--headless=new', '--use-angle=d3d11', '--ignore-gpu-blocklist', '--autoplay-policy=no-user-gesture-required', `--remote-debugging-port=${dbg}`, '--window-size=1280,720',
    `--user-data-dir=${prof}`, '--no-first-run', '--no-default-browser-check', '--mute-audio', 'about:blank'], { stdio: 'ignore' });
  let page;
  for (let i = 0; i < 80 && !page; i++) { await sleep(150); try { page = (await (await fetch(`http://127.0.0.1:${dbg}/json`)).json()).find((t) => t.type === 'page'); } catch {} }
  const ws = new WebSocket(page.webSocketDebuggerUrl); await new Promise((r) => ws.addEventListener('open', r));
  let id = 0; const wait = new Map(), seen = [], errs = new Set();
  ws.addEventListener('message', (e) => {
    const d = JSON.parse(e.data);
    if (d.id) { wait.get(d.id)(d.result || d.error); wait.delete(d.id); }
    else if (d.method === 'Runtime.consoleAPICalled') { const l = d.params.args.map((a) => a.value ?? a.description).join(' '); if (/SMOKE:/.test(l)) seen.push(l.trim()); if (/ERROR:/.test(l) && !errs.has(l)) { errs.add(l); console.log('[err]', l.trim()); } }
  });
  const cdp = (method, params = {}) => new Promise((r) => { wait.set(++id, r); ws.send(JSON.stringify({ id, method, params })); });
  const js = async (e) => { const r = await cdp('Runtime.evaluate', { expression: e, returnByValue: true, awaitPromise: true }); if (r.exceptionDetails) console.log('[js]', r.exceptionDetails.exception?.description); return r.result?.value; };
  const mouse = (type, x, y, button = 'left') => cdp('Input.dispatchMouseEvent', { type, x, y, button, clickCount: 1, buttons: type === 'mouseReleased' ? 0 : { none: 0, left: 1, right: 2, middle: 4 }[button] });
  const CODES = { Escape: 27, Space: 32, Enter: 13, Tab: 9, ArrowRight: 39, ArrowLeft: 37 };
  await cdp('Runtime.enable'); await cdp('Page.enable');
  await cdp('Emulation.setDeviceMetricsOverride', { width: 1280, height: 720, deviceScaleFactor: def.dpr || DPR, mobile: false });
  await cdp('Page.navigate', { url: `http://127.0.0.1:${port}/` });
  const t0 = Date.now();
  try {
    for (const step of def.steps.join(';').split(';').filter(Boolean)) {
      const at = step.indexOf(':'), cmd = at < 0 ? step : step.slice(0, at), arg = at < 0 ? '' : step.slice(at + 1), n = arg.split(',').map(Number);
      if (cmd === 'wait') await sleep(n[0] * 1000);
      else if (cmd === 'until') { const [text, s] = arg.split(','), stop = Date.now() + s * 1000; while (!seen.some((l) => l.includes(text)) && Date.now() < stop) await sleep(60); if (!seen.some((l) => l.includes(text))) console.log(name, 'never seen', text); }
      else if (cmd === 'skipto') { const [text, s] = arg.split(','); for (let i = 0; i < s * 2 && !seen.some((l) => l.includes(text)); i++) await js('__rec.skip(0.5)'); console.log(name, text, seen.some((l) => l.includes(text))); }
      else if (cmd === 'key') { const p = { key: arg === 'Space' ? ' ' : arg, code: arg, windowsVirtualKeyCode: CODES[arg] || arg.toUpperCase().charCodeAt(0) }; await cdp('Input.dispatchKeyEvent', { type: 'keyDown', ...p }); await sleep(60); await cdp('Input.dispatchKeyEvent', { type: 'keyUp', ...p }); await sleep(100); }
      else if (cmd === 'click' || cmd === 'rclick') { const b = cmd === 'click' ? 'left' : 'right'; await mouse('mouseMoved', n[0], n[1], 'none'); await mouse('mousePressed', n[0], n[1], b); await sleep(80); await mouse('mouseReleased', n[0], n[1], b); await sleep(120); }
      else if (cmd === 'move') { await mouse('mouseMoved', n[0], n[1], 'none'); await sleep(80); }
      else if (cmd === 'drag' || cmd === 'rdrag') { const b = cmd === 'drag' ? 'left' : 'right'; await mouse('mouseMoved', n[0], n[1], 'none'); await mouse('mousePressed', n[0], n[1], b); for (let k = 1; k <= 10; k++) { await sleep(25); await mouse('mouseMoved', n[0] + (n[2] - n[0]) * k / 10, n[1] + (n[3] - n[1]) * k / 10, b); } await sleep(80); await mouse('mouseReleased', n[2], n[3], b); await sleep(120); }
      else if (cmd === 'wheel') { await mouse('mouseMoved', n[0], n[1], 'none'); await cdp('Input.dispatchMouseEvent', { type: 'mouseWheel', x: n[0], y: n[1], deltaX: 0, deltaY: n[2] }); await sleep(120); }
      else if (cmd === 'skip') await js(`__rec.skip(${n[0]})`);
      else if (cmd === 'clip') {
        const p = arg.split(','), a = p.slice(2, 5).map(Number), b = p.length > 5 ? p.slice(5, 8).map(Number) : a;
        fs.rmSync(path.join(OUT, 'clips', p[0]), { recursive: true, force: true });
        console.log(name, 'clip', p[0], await js(`__rec.clip(${JSON.stringify(p[0])},${p[1]},${JSON.stringify(a)},${JSON.stringify(b)},${def.dpr || DPR},false)`), ((Date.now() - t0) / 1000).toFixed(0) + 's');
      } else if (cmd === 'still') {
        const p = arg.split(','), a = p.length > 1 ? p.slice(1, 4).map(Number) : [0, 0, 1280];
        await js(`__rec.clip('still-${p[0]}',0.01,${JSON.stringify(a)},${JSON.stringify(a)},${def.dpr || DPR},true)`); console.log(name, 'still', p[0]);
      } else console.log('unknown step', step);
    }
  } finally {
    if (process.argv.includes('--log')) console.log(seen.slice(-12).join('\n'));
    ws.close(); spawn('taskkill', ['/pid', String(proc.pid), '/T', '/F'], { stdio: 'ignore' }); srv.close(); srv.closeAllConnections?.();
    await sleep(500); try { fs.rmSync(prof, { recursive: true, force: true }); } catch {}
  }
}
(async () => {
  const only = flag('only', '').split(',').filter(Boolean);
  for (const [n, d] of Object.entries(SCENES)) if (!only.length || only.includes(n)) await scene(n, d);
  process.exit(0);
})().catch((e) => { console.error(e); process.exit(1); });
