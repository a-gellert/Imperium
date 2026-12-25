#!/usr/bin/env node
// Renders the Google Play ASO frames (1920x1080 PNG) from the clean raw stills captured by
// tools/screenshots/capture_raw.js. Each frame is an HTML/CSS composition (background glow,
// blurred gameplay backdrop, gold title, framed gameplay card, corner eagle medal, badge)
// rendered by headless Edge/Chrome over CDP.
//
// Usage:
//   node tools/screenshots/render_aso.js [--lang=en|ru|all] [--only=id,id] [--out=google_play_screenshots]
//        [--raw=out/store_raw] [--main-only=1]
//
// Output: <out>/<lang>/<NN_name>.png for the main store set, <out>/alternates/<lang>/<NN_name>.png
// for the optional extra frames.

const fs = require('fs');
const path = require('path');
const os = require('os');
const { spawn } = require('child_process');

const ROOT = path.resolve(__dirname, '..', '..');
const argv = process.argv.slice(2);
const opt = { lang: 'all', only: '', out: 'google_play_screenshots', raw: 'out/store_raw', 'main-only': '0' };
for (const a of argv) {
  const m = a.match(/^--([\w-]+)=(.*)$/);
  if (m) opt[m[1]] = m[2];
}
const RAW = path.resolve(ROOT, opt.raw);
const OUT = path.resolve(ROOT, opt.out);
const HTML_DIR = path.join(ROOT, 'out', 'aso_html');

// Localization copy for every frame. `raw` names the clean still under out/store_raw/<lang>/.
const SLIDES = [
  {
    id: '01_rule_the_ancient_world', raw: 'newgame_world', main: true,
    en: {
      tag: 'TURN-BASED STRATEGY', title: 'RULE THE ANCIENT WORLD!',
      sub: '19 great powers. 150 provinces. 120 turns.', badge: 'ANCIENT WORLD',
    },
    ru: {
      tag: 'ПОШАГОВАЯ СТРАТЕГИЯ', title: 'ПРАВЬ ДРЕВНИМ МИРОМ!',
      sub: '19 великих держав. 150 провинций. 120 ходов.', badge: 'АНТИЧНЫЙ МИР',
    },
  },
  {
    id: '02_command_your_armies', raw: 'map', main: true,
    en: {
      tag: 'CAMPAIGN MAP', title: 'COMMAND YOUR ARMIES!',
      sub: 'March, besiege and outmanoeuvre your rivals', badge: '30 PROVINCES',
    },
    ru: {
      tag: 'КАРТА КАМПАНИИ', title: 'ВЕДИ АРМИИ В ПОХОД!',
      sub: 'Марши, осады и манёвры против соперников', badge: '30 ПРОВИНЦИЙ',
    },
  },
  {
    id: '03_tactical_battles', raw: 'deploy', main: true,
    en: {
      tag: 'DEPLOY & COMMAND', title: 'TACTICAL BATTLES!',
      sub: 'Deploy regiments, pick formations, change orders on the fly', badge: 'LET BATTLE BEGIN',
    },
    ru: {
      tag: 'СТРОЙ И ПРИКАЗ', title: 'ТАКТИЧЕСКИЕ БОИ!',
      sub: 'Расставляйте полки, выбирайте строй и меняйте приказы в бою', badge: 'В БОЙ!',
    },
  },
  {
    id: '04_storm_the_walls', raw: 'siege_gate', main: true,
    en: {
      tag: 'SIEGES & ASSAULTS', title: 'STORM THE WALLS!',
      sub: 'Rams, ladders, towers, sorties and plunder', badge: 'SIEGE WARFARE',
    },
    ru: {
      tag: 'ОСАДЫ И ШТУРМЫ', title: 'ШТУРМУЙ СТЕНЫ!',
      sub: 'Таран, лестницы, башни, вылазки и добыча', badge: 'ОСАДНОЕ ДЕЛО',
    },
  },
  {
    id: '05_build_your_realm', raw: 'realm_reforms', main: true,
    en: {
      tag: 'GOVERN & REFORM', title: 'BUILD YOUR REALM!',
      sub: '15 reforms, laws, taxes, religion and a living economy', badge: '15 REFORMS',
    },
    ru: {
      tag: 'ПРАВЛЕНИЕ И РЕФОРМЫ', title: 'СОЗИДАЙ ДЕРЖАВУ!',
      sub: '15 реформ, законы, налоги, вера и живая экономика', badge: '15 РЕФОРМ',
    },
  },
  {
    id: '06_master_diplomacy', raw: 'diplomacy', main: true,
    en: {
      tag: 'WAR & DIPLOMACY', title: 'MASTER DIPLOMACY!',
      sub: 'Embassies, trade, marriages, alliances and coalitions', badge: 'WAR & PEACE',
    },
    ru: {
      tag: 'ВОЙНА И ДИПЛОМАТИЯ', title: 'ИСКУССТВО ПЕРЕГОВОРОВ!',
      sub: 'Посольства, торговля, браки, союзы и коалиции', badge: 'ВОЙНА И МИР',
    },
  },
  {
    id: '07_raise_your_legions', raw: 'recruit', main: true,
    en: {
      tag: '33 UNIT TYPES', title: 'RAISE YOUR LEGIONS!',
      sub: 'Infantry, cavalry, archers, elephants and mercenaries', badge: 'RECRUIT & COMMAND',
    },
    ru: {
      tag: '33 РОДА ВОЙСК', title: 'СОБЕРИ ЛЕГИОНЫ!',
      sub: 'Пехота, конница, лучники, слоны и наёмники', badge: 'НАБОР ВОЙСК',
    },
  },
  {
    id: '08_shape_your_destiny', raw: 'event', main: true,
    en: {
      tag: 'CHOICES & CONSEQUENCES', title: 'SHAPE YOUR DESTINY!',
      sub: 'Every event is a choice that shapes your realm', badge: 'YOUR CHOICE',
    },
    ru: {
      tag: 'ВЫБОР И ПОСЛЕДСТВИЯ', title: 'ВЕРШИ СУДЬБУ!',
      sub: 'Каждое событие — выбор, меняющий судьбу державы', badge: 'ТВОЙ ВЫБОР',
    },
  },
  // Optional alternates kept out of the 8-slot store set.
  {
    id: 'alt_victory_and_glory', raw: 'victory', main: false,
    en: {
      tag: 'DETAILED AFTERMATH', title: 'VICTORY & GLORY!',
      sub: 'Losses, morale, routs and turning points of every battle', badge: 'BATTLE REPORT',
    },
    ru: {
      tag: 'ПОДРОБНЫЕ ИТОГИ', title: 'ПОБЕДА И СЛАВА!',
      sub: 'Потери, мораль, бегство и переломные моменты каждого боя', badge: 'ОТЧЁТ О БОЕ',
    },
  },
  {
    id: 'alt_pick_your_power', raw: 'newgame_italy', main: false,
    en: {
      tag: 'CAMPAIGNS', title: 'PICK YOUR POWER!',
      sub: 'Rome, Samnium, Etruria, Tarentum, Lucania or Senones', badge: 'ITALY 343 BC',
    },
    ru: {
      tag: 'КАМПАНИИ', title: 'ВЫБЕРИ ДЕРЖАВУ!',
      sub: 'Рим, Самний, Этрурия, Тарент, Лукания или Сеноны', badge: 'ИТАЛИЯ 343 Г. ДО Н.Э.',
    },
  },
];

function findBrowser() {
  if (process.env.SMOKE_BROWSER && fs.existsSync(process.env.SMOKE_BROWSER)) return process.env.SMOKE_BROWSER;
  const cands = [
    'C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe',
    'C:/Program Files/Microsoft/Edge/Application/msedge.exe',
    'C:/Program Files/Google/Chrome/Application/chrome.exe',
    'C:/Program Files (x86)/Google/Chrome/Application/chrome.exe',
  ];
  const core = 'C:/Program Files (x86)/Microsoft/EdgeCore';
  if (fs.existsSync(core)) {
    const vers = fs.readdirSync(core).filter(d => /^\d/.test(d)).sort().reverse();
    for (const v of vers) cands.push(`${core}/${v}/msedge.exe`);
  }
  cands.push('C:/Program Files (x86)/Yandex/YandexBrowser/Application/browser.exe');
  return cands.find(p => fs.existsSync(p));
}

const b64 = (file, mime) => `data:${mime};base64,${fs.readFileSync(file).toString('base64')}`;
const FONT_TITLE = b64(path.join(ROOT, 'clients/defold/fonts/PTSerif-Bold.ttf'), 'font/ttf');
const FONT_UI = b64(path.join(ROOT, 'clients/defold/fonts/SourceSansPro-Regular.ttf'), 'font/ttf');
const EMBLEM = b64(path.join(__dirname, 'assets', 'emblem_rome_512.png'), 'image/png');

const CSS = `
@font-face { font-family: 'PT Serif'; src: url('${FONT_TITLE}') format('truetype'); font-weight: 700; font-style: normal; }
@font-face { font-family: 'Source Sans Pro'; src: url('${FONT_UI}') format('truetype'); font-weight: 400; font-style: normal; }
* { box-sizing: border-box; }
html, body { margin: 0; padding: 0; width: 1920px; height: 1080px; overflow: hidden; background: #080504; }
body { position: relative; font-family: 'Source Sans Pro', sans-serif; color: #f4ead6; }
.frame { position: absolute; inset: 0; overflow: hidden;
  background:
    radial-gradient(1200px 760px at 50% 30%, rgba(216,166,84,.26), transparent 64%),
    radial-gradient(900px 620px at 8% 88%, rgba(143,32,20,.30), transparent 70%),
    radial-gradient(820px 600px at 94% 82%, rgba(184,138,74,.16), transparent 72%),
    linear-gradient(180deg, #19110a 0%, #0e0805 54%, #070403 100%); }
.bgshot { position: absolute; inset: -80px; background-position: center; background-size: cover;
  filter: blur(48px) saturate(1.25) brightness(.58); opacity: .44; transform: scale(1.06); }
.bgwash { position: absolute; inset: 0;
  background: linear-gradient(180deg, rgba(9,5,3,.78) 0%, rgba(9,5,3,.46) 27%, rgba(9,5,3,.54) 70%, rgba(6,3,2,.93) 100%); }
.rays { position: absolute; inset: -260px -120px 0 -120px; opacity: .55;
  background: repeating-conic-gradient(from 202deg at 50% 16%, rgba(255,214,140,.045) 0deg 5deg, rgba(255,214,140,0) 5deg 14deg);
  -webkit-mask-image: radial-gradient(ellipse 70% 55% at 50% 20%, #000 0%, transparent 78%); mask-image: radial-gradient(ellipse 70% 55% at 50% 20%, #000 0%, transparent 78%); }
.vignette { position: absolute; inset: 0; background: radial-gradient(ellipse at 50% 48%, transparent 42%, rgba(0,0,0,.66) 100%); }
.top { position: absolute; left: 0; right: 0; top: 16px; display: flex; flex-direction: column; align-items: center; z-index: 5; }
.tag { display: inline-flex; align-items: center; justify-content: center; height: 38px; padding: 1px 27px 0;
  border: 2px solid rgba(228,176,94,.82); border-radius: 999px; background: rgba(14,9,6,.84);
  font-weight: 700; font-size: 20px; line-height: 1; letter-spacing: .17em; text-transform: uppercase; color: #f2cc84;
  text-shadow: 0 1px 0 rgba(0,0,0,.8); box-shadow: 0 6px 18px rgba(0,0,0,.5), inset 0 1px 0 rgba(255,240,200,.08); }
.title-wrap { position: relative; margin-top: 6px; height: 94px; width: 1820px; display: flex; align-items: center; justify-content: center;
  font-family: 'PT Serif', serif; font-weight: 700; font-size: 86px; line-height: 1; letter-spacing: .004em; text-transform: uppercase; white-space: nowrap; }
.title-stroke, .title-fill { display: block; }
.title-stroke { position: absolute; left: 0; right: 0; top: 0; bottom: 0; display: flex; align-items: center; justify-content: center;
  color: #1a0d06; -webkit-text-stroke: 15px #1a0d06; paint-order: stroke fill;
  filter: drop-shadow(0 6px 0 rgba(7,3,1,.72)) drop-shadow(0 12px 16px rgba(0,0,0,.6)); }
.title-fill { position: relative; background: linear-gradient(180deg, #fff9e6 0%, #fbe2a6 32%, #e9b158 62%, #bd7a2a 100%);
  -webkit-background-clip: text; background-clip: text; color: transparent; }
.sub-wrap { margin-top: 2px; width: 1780px; height: 42px; display: flex; align-items: center; justify-content: center; }
.sub { font-weight: 700; font-size: 30px; line-height: 1.15; letter-spacing: .012em; white-space: nowrap; color: #f7eedb;
  text-shadow: 0 2px 0 rgba(9,5,3,.95), 0 5px 14px rgba(0,0,0,.7); }
.card { position: absolute; left: 204px; top: 200px; width: 1512px; height: 850px; padding: 3px; border-radius: 30px;
  background: linear-gradient(180deg, #fae2ad 0%, #d19a49 30%, #865422 68%, #4d2c10 100%);
  box-shadow: 0 30px 78px rgba(0,0,0,.8), 0 0 76px rgba(216,166,84,.20), 0 2px 0 rgba(255,242,206,.24); z-index: 4; }
.bezel { width: 100%; height: 100%; border-radius: 27px; padding: 7px;
  background: linear-gradient(180deg, #342014 0%, #170e08 52%, #0b0604 100%); }
.screen { position: relative; width: 100%; height: 100%; border-radius: 20px; overflow: hidden; background: #000;
  box-shadow: inset 0 0 0 1px rgba(0,0,0,.9), inset 0 0 26px rgba(0,0,0,.35); }
.screen img { display: block; width: 100%; height: 100%; object-fit: cover; }
.screen .sheen { position: absolute; inset: 0; pointer-events: none;
  background: linear-gradient(118deg, rgba(255,255,255,.055) 0%, rgba(255,255,255,0) 28%, rgba(0,0,0,0) 76%, rgba(0,0,0,.12) 100%); }
.badge { position: absolute; right: 26px; bottom: 24px; z-index: 4; display: inline-flex; align-items: center; justify-content: center;
  height: 62px; padding: 2px 28px 0; border-radius: 17px; border: 3px solid #d8a654;
  background: linear-gradient(180deg, rgba(49,29,15,.97) 0%, rgba(20,11,6,.98) 100%);
  box-shadow: 0 10px 26px rgba(0,0,0,.65), inset 0 1px 0 rgba(255,238,200,.10), 0 0 20px rgba(216,166,84,.15); }
.badge-text { position: relative; font-weight: 700; font-size: 26px; line-height: 1; letter-spacing: .075em; text-transform: uppercase; white-space: nowrap; }
.badge-stroke { position: absolute; left: 0; top: 0; right: 0; bottom: 0; color: #1a0d06; -webkit-text-stroke: 8px #1a0d06; paint-order: stroke fill;
  filter: drop-shadow(0 3px 0 rgba(0,0,0,.55)); }
.badge-fill { position: relative; background: linear-gradient(180deg, #fff4cf 0%, #f8d991 44%, #e0a64a 100%); -webkit-background-clip: text; background-clip: text; color: transparent; }
.medal { position: absolute; left: 162px; top: 904px; width: 182px; height: 182px; border-radius: 50%; padding: 8px; z-index: 6;
  background: conic-gradient(from 205deg, #fbe7b0 0deg, #c18737 70deg, #f8dda0 135deg, #8e5a22 205deg, #f9e2a6 270deg, #b5792d 325deg, #fbe7b0 360deg);
  box-shadow: 0 18px 34px rgba(0,0,0,.72), 0 0 30px rgba(216,166,84,.28), inset 0 1px 1px rgba(255,255,255,.55); }
.medal-inner { width: 100%; height: 100%; border-radius: 50%; display: flex; align-items: center; justify-content: center;
  background: radial-gradient(circle at 35% 28%, #9a3120 0%, #641c12 48%, #2c0c08 100%);
  border: 2px solid rgba(255,228,166,.55);
  box-shadow: inset 0 0 0 4px rgba(24,9,4,.52), inset 0 8px 18px rgba(255,200,120,.14), inset 0 -10px 20px rgba(0,0,0,.52); }
.medal-inner img { width: 108px; height: 108px; display: block; filter: drop-shadow(0 3px 4px rgba(0,0,0,.55)); }
`;

function pageHtml(lang, s, rawDataUri, copy) {
  const rawUrl = JSON.stringify(rawDataUri);
  return `<!DOCTYPE html>
<html lang="${lang}"><head><meta charset="utf-8"><title>render</title>
<style>${CSS}</style></head>
<body>
<div class="frame">
  <div class="bgshot" id="bg"></div>
  <div class="bgwash"></div>
  <div class="rays"></div>
  <div class="vignette"></div>
  <div class="top">
    <div class="tag" data-fit="1740">${copy.tag}</div>
    <div class="title-wrap" data-fit="1760">
      <span class="title-stroke">${copy.title}</span>
      <span class="title-fill">${copy.title}</span>
    </div>
    <div class="sub-wrap"><div class="sub" data-fit="1760">${copy.sub}</div></div>
  </div>
  <div class="card">
    <div class="bezel">
      <div class="screen">
        <img id="shot" alt="">
        <div class="sheen"></div>
      </div>
    </div>
  </div>
  <div class="badge">
    <div class="badge-text"><span class="badge-stroke">${copy.badge}</span><span class="badge-fill">${copy.badge}</span></div>
  </div>
  <div class="medal"><div class="medal-inner"><img src="${EMBLEM}" alt=""></div></div>
</div>
<script>
(function(){
  document.getElementById('bg').style.backgroundImage = 'url(' + ${rawUrl} + ')';
  const im = document.getElementById('shot');
  im.src = ${rawUrl};
  function fit(el, max) {
    const isTitle = el.classList.contains('title-wrap');
    const child = isTitle ? el.querySelector('.title-fill') : el;
    let fs = parseFloat(getComputedStyle(child).fontSize);
    const min = Math.max(20, fs * 0.68);
    while (child.getBoundingClientRect().width > max && fs > min) {
      fs -= 0.5;
      if (isTitle) el.style.fontSize = fs + 'px'; else el.style.fontSize = fs + 'px';
    }
  }
  function done() {
    for (const el of document.querySelectorAll('[data-fit]')) fit(el, Number(el.dataset.fit));
    requestAnimationFrame(() => requestAnimationFrame(() => { document.title = 'READY'; }));
  }
  const ready = () => {
    Promise.all([document.fonts.ready, im.decode ? im.decode().catch(()=>{}) : Promise.resolve()]).then(done, done);
  };
  if (document.readyState === 'complete') ready(); else window.addEventListener('load', ready);
})();
</script>
</body></html>`;
}

const sleep = ms => new Promise(r => setTimeout(r, ms));

async function main() {
  const browser = findBrowser();
  if (!browser) { console.error('No Edge/Chrome found; set SMOKE_BROWSER'); process.exit(1); }
  const langs = opt.lang === 'all' ? ['en', 'ru'] : [opt.lang];
  const only = opt.only ? new Set(opt.only.split(',')) : null;
  const jobs = [];
  for (const lang of langs) {
    for (const s of SLIDES) {
      if (only && !only.has(s.id) && !only.has(s.raw)) continue;
      if (opt['main-only'] === '1' && !s.main) continue;
      const rawPath = path.join(RAW, lang, s.raw + '.png');
      if (!fs.existsSync(rawPath)) { console.error('missing raw:', path.relative(ROOT, rawPath)); process.exitCode = 1; continue; }
      jobs.push({ lang, slide: s, rawPath });
    }
  }
  if (!jobs.length) { console.error('nothing to render'); process.exit(1); }
  fs.mkdirSync(HTML_DIR, { recursive: true });
  const profile = fs.mkdtempSync(path.join(os.tmpdir(), 'imperium-aso-'));
  const port = 9460 + Math.floor(Math.random() * 200);
  console.log('browser:', browser);
  const proc = spawn(browser, [
    '--headless=new', '--disable-gpu', '--hide-scrollbars', `--remote-debugging-port=${port}`,
    `--user-data-dir=${profile}`, '--no-first-run', '--no-default-browser-check',
    '--force-device-scale-factor=1', '--window-size=1920,1080', 'about:blank',
  ], { stdio: 'ignore' });

  let page = null;
  for (let i = 0; i < 100 && !page; i++) {
    try {
      const list = await (await fetch(`http://127.0.0.1:${port}/json/list`)).json();
      page = list.find(t => t.type === 'page');
    } catch (e) { /* browser still starting */ }
    if (!page) await sleep(150);
  }
  if (!page) { proc.kill(); console.error('CDP connect failed'); process.exit(1); }
  const ws = new WebSocket(page.webSocketDebuggerUrl);
  await new Promise(r => ws.addEventListener('open', r));
  let id = 0;
  const pending = new Map();
  ws.addEventListener('message', ev => {
    const m = JSON.parse(ev.data);
    if (m.id && pending.has(m.id)) { pending.get(m.id)(m); pending.delete(m.id); }
  });
  const send = (method, params = {}) => new Promise(res => {
    const i = ++id; pending.set(i, res); ws.send(JSON.stringify({ id: i, method, params }));
  });
  const evalJs = async expr => {
    const r = await send('Runtime.evaluate', { expression: expr, returnByValue: true, awaitPromise: true });
    return r.result && r.result.result ? r.result.result.value : undefined;
  };
  await send('Page.enable');
  await send('Runtime.enable');
  await send('Emulation.setDeviceMetricsOverride', { width: 1920, height: 1080, deviceScaleFactor: 1, mobile: false });

  let rendered = 0;
  for (const { lang, slide, rawPath } of jobs) {
    const copy = slide[lang];
    const rawDataUri = b64(rawPath, 'image/png');
    const html = pageHtml(lang, slide, rawDataUri, copy);
    const htmlPath = path.join(HTML_DIR, `${lang}_${slide.id}.html`);
    fs.writeFileSync(htmlPath, html);
    const url = 'file:///' + htmlPath.replace(/\\/g, '/');
    await send('Page.navigate', { url });
    let ready = false;
    for (let i = 0; i < 100 && !ready; i++) {
      await sleep(80);
      ready = (await evalJs(`document.readyState === 'complete' && document.title === 'READY'`)) === true;
    }
    if (!ready) { console.error('render timeout:', lang, slide.id); process.exitCode = 1; continue; }
    const info = await evalJs(`(() => {
      const q = s => { const e = document.querySelector(s); const r = e.getBoundingClientRect(); return [Math.round(r.left), Math.round(r.top), Math.round(r.width), Math.round(r.height)]; };
      return { title: getComputedStyle(document.querySelector('.title-wrap')).fontSize, titleBox: q('.title-fill'), sub: getComputedStyle(document.querySelector('.sub')).fontSize, subBox: q('.sub'), badge: q('.badge') };
    })()`);
    const shot = await send('Page.captureScreenshot', { format: 'png', captureBeyondViewport: false, fromSurface: true });
    const buf = Buffer.from(shot.result.data, 'base64');
    const dir = slide.main ? path.join(OUT, lang) : path.join(OUT, 'alternates', lang);
    fs.mkdirSync(dir, { recursive: true });
    const outPath = path.join(dir, slide.id + '.png');
    fs.writeFileSync(outPath, buf);
    rendered++;
    console.log(`rendered ${path.relative(ROOT, outPath)}  (${buf.length} bytes)  title ${info.title} sub ${info.sub} badge ${info.badge[2]}x${info.badge[3]}`);
  }
  ws.close();
  try { proc.kill(); } catch {}
  await sleep(300);
  try { fs.rmSync(profile, { recursive: true, force: true }); } catch {}
  console.log(`done: ${rendered} frame(s)`);
  process.exit(process.exitCode || 0);
}

main().catch(e => { console.error(e); process.exit(1); });
