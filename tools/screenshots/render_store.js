#!/usr/bin/env node
// Five English Google Play screenshots (1920x1080) from clean 16:9 game stills.
// Usage: node tools/screenshots/render_store.js [--stills=out/trailer/stills] [--out=google_play_2026_12/screenshots]
// One still can be replaced: --siege=path/to.png (also --world, --battle, --reforms, --houses).
// Under the browser lock: out/trailer/browser.lock
const fs = require('fs');
const path = require('path');
const os = require('os');
const { spawn } = require('child_process');
const { pathToFileURL } = require('url');

const ROOT = path.resolve(__dirname, '..', '..');
const opt = { stills: 'out/trailer/stills', out: 'google_play_2026_12/screenshots' };
for (const a of process.argv.slice(2)) { const m = a.match(/^--([\w-]+)=(.*)$/); if (m) opt[m[1]] = m[2]; }

// y0: first visible row of the still, in 720p rows. CROP rows are shown: map stills lose only the
// game's top bar, window stills (reforms, houses) lose only the dimmed margins around the window.
const CROP = 656;
const SLIDES = [
  ['01_rule_the_ancient_world', 'world', 36, 'Rule the Ancient World', '19 powers · 150 provinces · 120 turns'],
  ['02_lead_every_battle', 'battle', 64, 'Lead Every Battle', '51 unit types, from Roman legions to war elephants'],
  ['03_storm_the_walls', 'siege', 64, 'Storm the Walls', 'Rams at the gate, ladders on the walls'],
  ['04_forge_your_state', 'reforms', 42, 'Forge Your State', '16 pairs of reforms: adopt one, lose the other'],
  ['05_master_the_great_houses', 'houses', 42, 'Master the Great Houses', 'Every house has a rival, a home and an old dream'],
];
const W = 1740, H = Math.round(CROP * W / 1280), TOP = 174;

const url = f => pathToFileURL(f).href;
const cinzel = path.join(ROOT, 'tools/trailer/fonts/Cinzel.ttf');
const TITLE_FONT = fs.existsSync(cinzel) ? cinzel : path.join(ROOT, 'clients/defold/fonts/PTSerif-Bold.ttf');
const UI_FONT = path.join(ROOT, 'clients/defold/fonts/SourceSansPro-Regular.ttf');

// Seeded embers in the title band and side margins, never over the game.
function embers(seed) {
  let s = seed * 7919 + 17;
  const rnd = () => (s = (s * 48271) % 2147483647) / 2147483647;
  let out = '';
  for (let i = 0; i < 70; i++) {
    const side = i % 3;
    const x = side === 0 ? rnd() * 420 + (rnd() < .5 ? 20 : 1480) : (side === 1 ? rnd() * 78 : 1842 + rnd() * 74);
    const y = side === 0 ? 12 + rnd() * 150 : 150 + rnd() * 920;
    const r = 1.5 + rnd() * rnd() * 5;
    out += `<i style="left:${x}px;top:${y}px;width:${r}px;height:${r}px;opacity:${.35 + rnd() * .65};box-shadow:0 0 ${r * 3}px ${r}px rgba(255,120,30,.55)"></i>`;
  }
  return out;
}

function html(n, still, y0, title, sub) {
  return `<!doctype html><meta charset="utf-8"><style>
@font-face{font-family:T;src:url('${url(TITLE_FONT)}');font-weight:400 900}
@font-face{font-family:U;src:url('${url(UI_FONT)}')}
html,body{margin:0;width:1920px;height:1080px;overflow:hidden;background:#070403}
div,i{position:absolute}
.bg{inset:-60px;background:url('${url(still)}') center/cover;filter:blur(30px) brightness(.32) saturate(1.2)}
.wash{inset:0;background:radial-gradient(900px 260px at 50% 0,rgba(190,90,30,.42),transparent 70%),linear-gradient(180deg,rgba(8,4,2,.82),rgba(8,4,2,.35) 30%,rgba(8,4,2,.6))}
.vig{inset:0;background:radial-gradient(ellipse at 50% 50%,transparent 55%,rgba(0,0,0,.75))}
i{border-radius:50%;background:#ffd27a}
h1,p{position:absolute;left:0;width:1920px;margin:0;text-align:center;white-space:nowrap}
h1{top:6px;height:116px;font:800 104px/116px T,serif;letter-spacing:.02em;text-transform:uppercase}
h1 span{position:absolute;left:0;right:0}
.st{color:#1c0d04;-webkit-text-stroke:12px #1c0d04;text-shadow:0 7px 18px #000}
.fl{background:linear-gradient(180deg,#fff6d8 22%,#f6d080 48%,#c98a32 68%,#f0c466 84%);-webkit-background-clip:text;color:transparent}
p{top:120px;font:38px/46px U,sans-serif;color:#f3e6c8;letter-spacing:.03em;text-shadow:0 2px 3px #000,0 0 14px #000}
.bez{left:${(1920 - W) / 2 - 5}px;top:${TOP - 5}px;width:${W}px;height:${H}px;padding:5px;border-radius:8px;
 background:linear-gradient(160deg,#f6d993,#8a5a1f 30%,#d9aa55 55%,#6e4516 80%,#e8c377);
 box-shadow:0 0 0 2px #1c0d04,0 18px 60px rgba(0,0,0,.85),0 0 46px rgba(214,140,50,.28)}
.scr{left:5px;top:5px;width:${W}px;height:${H}px;overflow:hidden;background:#000}
.scr img{position:absolute;left:0;top:${-y0 * W / 1280}px;width:${W}px}
</style><div class="bg"></div><div class="wash"></div><div class="vig"></div>${embers(n)}
<h1><span class="st">${title}</span><span class="fl">${title}</span></h1><p>${sub}</p>
<div class="bez"><div class="scr"><img src="${url(still)}"></div></div>`;
}

const sleep = ms => new Promise(r => setTimeout(r, ms));

async function main() {
  const browser = [process.env.SMOKE_BROWSER,
    'C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe',
    'C:/Program Files/Microsoft/Edge/Application/msedge.exe',
    'C:/Program Files/Google/Chrome/Application/chrome.exe'].find(p => p && fs.existsSync(p));
  if (!browser) throw new Error('No Edge/Chrome found; set SMOKE_BROWSER');
  const stills = path.resolve(ROOT, opt.stills);
  const jobs = SLIDES.map(s => ({ s, still: opt[s[1]] ? path.resolve(ROOT, opt[s[1]]) : path.join(stills, s[1] + '.png') }));
  const missing = jobs.filter(j => !fs.existsSync(j.still)).map(j => j.s[1]);
  if (missing.length) throw new Error('missing stills: ' + missing.join(', '));
  const out = path.resolve(ROOT, opt.out);
  fs.mkdirSync(out, { recursive: true });
  const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'imperium-store-'));
  const port = 9660 + Math.floor(Math.random() * 200);
  const proc = spawn(browser, ['--headless=new', '--disable-gpu', '--hide-scrollbars', '--allow-file-access-from-files',
    `--remote-debugging-port=${port}`, `--user-data-dir=${path.join(tmp, 'profile')}`, '--no-first-run',
    '--no-default-browser-check', '--force-device-scale-factor=1', '--window-size=1920,1080', 'about:blank'], { stdio: 'ignore' });
  try {
    let page = null;
    for (let i = 0; i < 100 && !page; i++) {
      try { page = (await (await fetch(`http://127.0.0.1:${port}/json/list`)).json()).find(t => t.type === 'page'); } catch (e) { /* starting */ }
      if (!page) await sleep(150);
    }
    if (!page) throw new Error('CDP connect failed');
    const ws = new WebSocket(page.webSocketDebuggerUrl);
    await new Promise(r => ws.addEventListener('open', r));
    let id = 0;
    const pending = new Map();
    ws.addEventListener('message', ev => { const m = JSON.parse(ev.data); if (pending.has(m.id)) { pending.get(m.id)(m); pending.delete(m.id); } });
    const send = (method, params = {}) => new Promise(res => { const i = ++id; pending.set(i, res); ws.send(JSON.stringify({ id: i, method, params })); });
    await send('Page.enable');
    await send('Emulation.setDeviceMetricsOverride', { width: 1920, height: 1080, deviceScaleFactor: 1, mobile: false });
    for (const [n, j] of jobs.entries()) {
      const [name, , y0, title, sub] = j.s;
      const file = path.join(tmp, name + '.html');
      fs.writeFileSync(file, html(n + 1, j.still, y0, title, sub));
      await send('Page.navigate', { url: url(file) });
      await sleep(250);
      const ready = await send('Runtime.evaluate', { awaitPromise: true, returnByValue: true, expression:
        `new Promise(r => { const go = () => document.fonts.ready.then(() => Promise.all([...document.images].map(i => i.decode())))
          .then(() => requestAnimationFrame(() => requestAnimationFrame(() => r(document.querySelector('.fl').getClientRects()[0].width))));
          document.readyState === 'complete' ? go() : addEventListener('load', go); })` });
      if (!ready.result || ready.result.exceptionDetails) throw new Error('page failed: ' + name);
      const shot = await send('Page.captureScreenshot', { format: 'png' });
      fs.writeFileSync(path.join(out, name + '.png'), Buffer.from(shot.result.data, 'base64'));
      console.log('wrote', path.relative(ROOT, path.join(out, name + '.png')));
    }
    await send('Browser.close');
  } finally {
    proc.kill();
    await sleep(500);
    try { fs.rmSync(tmp, { recursive: true, force: true }); } catch (e) { /* profile still locked */ }
  }
  process.exit(0);
}
main().catch(e => { console.error(e.message); process.exit(1); });
