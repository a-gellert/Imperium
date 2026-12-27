// Browser smoke test for the HTML5 bundle: serves it locally, drives headless Edge/Chrome over CDP,
// counts Lua/JS errors and saves screenshots. The Playgama bridge runs in its "mock" platform.
//
// Usage:
//   node tools/web_smoke.js <bundle_dir> <out_dir> [--size=960x540] [--secs=8] [--lang=en] [--seed=54]
//        [--cfg=potato_war.cheats=1,potato_war.skip_onboarding=1]
//        [--touch=1 --dpr=2]   a phone: touch input, coarse pointer
//        [--steps="wait:6;shot:menu;click:480,300;key:Escape;drag:300,300,200,350;hide;wait:1;show;js:window._isEngineLoopPaused"]
//
// Steps: wait:<s> | until:<log text>,<max s> | shot:<name> | click:<x>,<y> | rclick:<x>,<y> | keydown:<Key> | keyup:<Key> | drag:<x1>,<y1>,<x2>,<y2> | key:<Key> (Escape, Space, ArrowLeft, F10...)
//        hold:<Key>,<s> | hide | show (simulated tab visibility change) | js:<expression> (prints the result)
//        follow:<n>|all (presses n times what the adviser of the tutorial points at)
//        rdrag, mdrag:<x1>,<y1>,<x2>,<y2>[,<shot>] (right and middle button) | dclick, rdclick, dtap:<x>,<y> (twice)
//        tap:<x>,<y> | hold1:<x>,<y>,<s>[,<shot>] | swipe:<x1>,<y1>,<x2>,<y2> | pinch:<x>,<y>,<from>,<to> (fingers, with --touch=1)
//        profile:<s> (functions that take the most time)
// Exit code is 1 when Lua/JS errors were seen, so it can gate a build.
const fs = require('fs');
const path = require('path');
const http = require('http');
const { spawn } = require('child_process');

const [, , BUNDLE, OUT, ...rest] = process.argv;
if (!BUNDLE || !OUT) {
  console.error('usage: node tools/web_smoke.js <bundle_dir> <out_dir> [--size=WxH] [--steps=...]');
  process.exit(2);
}
const opt = { touch: '', dpr: '1', size: '960x540', secs: '8', lang: '', seed: '', steps: '', cfg: '', poki: '' };
for (const a of rest) {
  const m = a.match(/^--(\w+)=(.*)$/);
  if (m) opt[m[1]] = m[2];
}
let [VW, VH] = opt.size.split('x').map(Number);
if (!Number.isFinite(VW) || !Number.isFinite(VH)) {
  console.error('bad --size:', JSON.stringify(opt.size));
  process.exit(2);
}
const PORT = 8760 + Math.floor(Math.random() * 400);
const DBG_PORT = 9360 + Math.floor(Math.random() * 400);

// Served instead of the real Poki CDN script when --poki=1 is passed. The
// extension's HTML5 template calls poki_sdk_loaded() from the tag's onload, so
// init/gameLoadingFinished/gameplay flow can be verified without the network.
const POKI_MOCK = `(function () {
  var log = [];
  window.__pokiLog = log;
  function note(name, extra) {
    log.push({ name: name, t: Date.now(), extra: extra || null });
    if (log.length > 80) log.shift();
  }
  window.PokiSDK = {
    log: log,
    init: function () { note('init'); return Promise.resolve(); },
    gameLoadingProgress: function () { note('gameLoadingProgress'); },
    gameLoadingFinished: function () { note('gameLoadingFinished'); },
    gameplayStart: function () { note('gameplayStart'); },
    gameplayStop: function () { note('gameplayStop'); },
    happyTime: function () { note('happyTime'); },
    commercialBreak: function (onStart) {
      note('commercialBreak');
      if (typeof onStart === 'function') onStart();
      return new Promise(function (resolve) {
        setTimeout(function () { note('commercialBreakEnd'); resolve(); }, 450);
      });
    },
    rewardedBreak: function (options) {
      note('rewardedBreak');
      if (options && typeof options.onStart === 'function') options.onStart();
      return Promise.resolve(true);
    },
    getLanguage: function () { return 'en'; },
    measure: function (category, what, action) { note('measure', [category, what, action]); },
    setDebug: function () {},
    captureError: function (error) { note('captureError', String(error)); },
    shareableURL: function () { return Promise.resolve(location.href); },
    getURLParam: function () { return null; },
    getDeviceInfo: function () { return { category: 'desktop' }; },
    movePill: function () {},
    getUser: function () { return Promise.resolve(null); },
    getToken: function () { return Promise.resolve(null); },
    login: function () { return Promise.resolve(); },
    openExternalLink: function (url) { note('openExternalLink', url); }
  };
})();
`;
function findPlaywrightChrome() {
  const base = path.join(process.env.LOCALAPPDATA || '', 'ms-playwright');
  if (!base || !fs.existsSync(base)) return null;
  const dirs = fs.readdirSync(base);
  for (const dir of dirs) {
    if (dir.startsWith('chromium_headless_shell-')) {
      const exe = path.join(base, dir, 'chrome-headless-shell-win64', 'chrome-headless-shell.exe');
      if (fs.existsSync(exe)) return exe;
    }
  }
  for (const dir of dirs) {
    if (dir.startsWith('chromium-')) {
      const exe = path.join(base, dir, 'chrome-win64', 'chrome.exe');
      if (fs.existsSync(exe)) return exe;
    }
  }
  return null;
}
const BROWSER = process.env.SMOKE_BROWSER || [
  'C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe',
  'C:/Program Files/Google/Chrome/Application/chrome.exe',
  '/usr/bin/google-chrome',
  '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',
].find(p => fs.existsSync(p)) || findPlaywrightChrome();

if (!BROWSER) { console.error('No Edge/Chrome found'); process.exit(1); }
fs.mkdirSync(OUT, { recursive: true });

function patchedIndex() {
  let html = fs.readFileSync(path.join(BUNDLE, 'index.html'), 'utf8');
  const args = [];
  if (opt.lang) args.push(`--config=potato_war.lang=${opt.lang}`);
  if (opt.cfg) for (const kv of opt.cfg.split(',')) args.push(`--config=${kv}`);
  if (args.length) {
    const re = /(<script id=["']engine-setup["'][^>]*>)/;
    if (!re.test(html)) console.error('WARN: engine-setup script tag not found, parameters not injected');
    html = html.replace(re, `$1\nCUSTOM_PARAMETERS["engine_arguments"] = ${JSON.stringify(args)};`);
  }
  if (opt.poki) {
    const re = /<script[^>]*src="[^"]*poki-sdk\.js"[^>]*><\/script>/;
    if (re.test(html)) {
      html = html.replace(re, '<script defer src="/__poki-mock.js" onload="poki_sdk_loaded()"></script>');
    } else {
      console.error('WARN: Poki SDK script tag not found, Poki mock not injected');
    }
  }
  if (opt.lang) {
    html = html.replace('<head>', `<head>\n<script>Object.defineProperty(navigator, 'language', { get: function () { return '${opt.lang}'; } });
Object.defineProperty(navigator, 'languages', { get: function () { return ['${opt.lang}']; } });</script>`);
  }
  if (opt.seed) html = html.replace('<head>', `<head>\n<script>window.IMPERIUM_SEED = '${Number(opt.seed)}';</script>`);
  return html;
}

const MIME = {
  '.html': 'text/html', '.js': 'application/javascript', '.wasm': 'application/wasm', '.css': 'text/css',
  '.png': 'image/png', '.json': 'application/json', '.ogg': 'audio/ogg',
};
const srv = http.createServer((req, res) => {
  const url = decodeURIComponent(req.url.split('?')[0]);
  if (opt.poki && url === '/__poki-mock.js') {
    res.writeHead(200, { 'Content-Type': 'application/javascript' });
    res.end(POKI_MOCK);
    return;
  }
  if (url === '/' || url === '/index.html') {
    res.writeHead(200, { 'Content-Type': 'text/html' });
    res.end(patchedIndex());
    return;
  }
  const root = path.resolve(BUNDLE);
  const fp = path.resolve(path.join(root, url));
  if (fp.startsWith(root)) {
    if (fs.existsSync(fp) && fs.statSync(fp).isFile()) {
      res.writeHead(200, { 'Content-Type': MIME[path.extname(fp)] || 'application/octet-stream' });
      fs.createReadStream(fp).pipe(res);
      return;
    }
  }
  res.writeHead(404); res.end();
});

srv.listen(PORT, '127.0.0.1', async () => {
  // A fresh profile every time: a leftover one would bring its saved campaign into the menu.
  const userData = path.resolve(OUT, `_prof_${PORT}_${process.pid}_${Date.now()}`);
  const proc = spawn(BROWSER, [
    '--headless=new', '--disable-gpu', '--use-angle=swiftshader', '--enable-unsafe-swiftshader',
    '--autoplay-policy=no-user-gesture-required', `--remote-debugging-port=${DBG_PORT}`,
    `--window-size=${VW},${VH}`, `--user-data-dir=${userData}`,
    '--no-first-run', '--no-default-browser-check', '--mute-audio', `http://127.0.0.1:${PORT}/`,
  ], { stdio: 'ignore' });
  console.error(`browser ${path.basename(BROWSER)} pid=${proc.pid} ui=${PORT} cdp=${DBG_PORT}`);
  proc.on('error', e => console.error('browser error:', e.message));
  proc.on('exit', (code, sig) => console.error('browser exit:', code, sig));

  const killBrowser = () => {
    if (!proc || proc.killed) return;
    try {
      if (process.platform === 'win32') {
        spawn('taskkill', ['/pid', String(proc.pid), '/T', '/F'], { stdio: 'ignore' });
      } else {
        proc.kill('SIGKILL');
      }
    } catch {}
  };

  const sleep = ms => new Promise(r => setTimeout(r, ms));
  let ws;
  let lastList = null;
  let lastErr = null;
  for (let i = 0; i < 160; i++) {  // up to 40 s: several browsers starting at once are slow
    await sleep(250);
    try {
      lastList = await (await fetch(`http://127.0.0.1:${DBG_PORT}/json`)).json();
      const page = lastList.find(t => t.type === 'page');
      if (page) { ws = new WebSocket(page.webSocketDebuggerUrl); break; }
    } catch (e) { lastErr = e; }
  }
  if (!ws) {
    killBrowser();
    srv.close();
    console.error('CDP connect failed', lastErr ? String(lastErr.message) : '', lastList ? JSON.stringify(lastList).slice(0, 300) : 'no /json');
    process.exit(1);
  }

  let msgId = 0;
  let errors = 0;
  let screencast = null;
  const cdp = (method, params = {}) => new Promise(res => {
    const id = ++msgId;
    const onMsg = ev => {
      const d = JSON.parse(ev.data);
      if (d.id === id) { ws.removeEventListener('message', onMsg); res(d.result); }
    };
    ws.addEventListener('message', onMsg);
    ws.send(JSON.stringify({ id, method, params }));
  });
  let silent = false;  // the tutorial got stuck: the rest of the scenario makes no sense
  let followed = 0;  // lines of the log already answered by follow
  const seen = [];  // SMOKE: lines of the game log
  ws.addEventListener('message', ev => {
    const d = JSON.parse(ev.data);
    if (d.method === 'Page.screencastFrame') {
      if (screencast) {
        const p = path.join(OUT, `${screencast.name}_${String(screencast.n++).padStart(4, '0')}.jpg`);
        fs.writeFileSync(p, Buffer.from(d.params.data, 'base64'));
      }
      ws.send(JSON.stringify({ id: ++msgId, method: 'Page.screencastFrameAck', params: { sessionId: d.params.sessionId } }));
      return;
    }
    if (d.method === 'Runtime.consoleAPICalled') {
      const line = d.params.args.map(a => a.value !== undefined ? a.value : a.description).join(' ');
      if (/ERROR:SCRIPT|ERROR:GAMEOBJECT|ERROR:GUI|ERROR:ENGINE|stack traceback|attempt to (index|call|perform|compare|concatenate)|Out of \w+ resources/.test(line)) {
        errors++;
        console.log('[lua-err]', line.trim());
      } else if (/SMOKE:/.test(line)) { seen.push(line); console.log('[smoke]', line.trim()); }
      else if (process.env.SMOKE_VERBOSE) console.log('[console]', line.trim());
    } else if (d.method === 'Runtime.exceptionThrown') {
      errors++;
      const ex = d.params.exceptionDetails;
      console.error('[js-err]', ex.text, ex.exception && ex.exception.description);
    }
  });

  await new Promise(r => ws.addEventListener('open', r));
  await cdp('Runtime.enable');
  await cdp('Page.enable');
  await cdp('Emulation.setDeviceMetricsOverride', { width: VW, height: VH, deviceScaleFactor: Number(opt.dpr) || 1, mobile: !!opt.touch });
  if (opt.touch) {
    await cdp('Emulation.setTouchEmulationEnabled', { enabled: true, maxTouchPoints: 5 });
    await cdp('Page.reload');  // the game asks for the kind of pointer when it starts
  }

  const shot = async name => {
    const s = await cdp('Page.captureScreenshot', { format: 'png' });
    const p = path.join(OUT, `${name}_${VW}x${VH}.png`);
    fs.writeFileSync(p, Buffer.from(s.data, 'base64'));
    console.log('shot:', p);
  };
  const evalJs = async expr => {
    const r = await cdp('Runtime.evaluate', { expression: expr, returnByValue: true, awaitPromise: true });
    return r && r.result ? r.result.value : undefined;
  };
  const mouse = (type, x, y, button = 'left') => cdp('Input.dispatchMouseEvent', { type, x, y, button, clickCount: 1, buttons: type === 'mouseReleased' ? 0 : { left: 1, right: 2, middle: 4 }[button] });
  const fingers = (type, ...pts) => cdp('Input.dispatchTouchEvent', { type, touchPoints: pts.map(([x, y], id) => ({ x, y, id })) });
  const KEYS = {
    Escape: 27, Space: 32, ArrowLeft: 37, ArrowUp: 38, ArrowRight: 39, ArrowDown: 40, Enter: 13,
    F6: 117, F7: 118, F8: 119, F9: 120, F10: 121, KeyQ: 81, KeyA: 65, KeyD: 68, KeyW: 87, Digit1: 49, Digit2: 50, Backspace: 8, Tab: 9, ShiftLeft: 16,
  };
  const key = async (name, type) => {
    const code = KEYS[name] || name.toUpperCase().charCodeAt(0);
    await cdp('Input.dispatchKeyEvent', { type, key: name === 'Space' ? ' ' : name, code: name, windowsVirtualKeyCode: code, nativeVirtualKeyCode: code });
  };
  const setHidden = hidden => evalJs(`(function(){
    Object.defineProperty(document, 'hidden', { configurable: true, get: function(){ return ${hidden}; } });
    Object.defineProperty(document, 'visibilityState', { configurable: true, get: function(){ return '${hidden ? 'hidden' : 'visible'}'; } });
    document.dispatchEvent(new Event('visibilitychange'));
    return document.visibilityState;
  })()`);

  if (!opt.steps) {
    await sleep(Number(opt.secs) * 1000);
    await shot('boot');
  } else {
    for (const step of opt.steps.split(';').filter(Boolean)) {
      if (silent) break;
      const idx = step.indexOf(':');
      const cmd = idx < 0 ? step : step.slice(0, idx);
      const arg = idx < 0 ? '' : step.slice(idx + 1);
      const n = arg.split(',').map(Number);
      if (cmd === 'wait') await sleep(n[0] * 1000);
      else if (cmd === 'until') {
        const [text, secs] = arg.split(',');
        const stop = Date.now() + Number(secs) * 1000;
        while (!seen.some(l => l.includes(text)) && Date.now() < stop) await sleep(200);
      }
      else if (cmd === 'play') {
        // play:<text>,<secs> ends turns, answers events with the first choice and leaves battles to the generals until the line appears
        const cut = arg.lastIndexOf(','), text = arg.slice(0, cut), stop = Date.now() + Number(arg.slice(cut + 1)) * 1000;
        const click = async (x, y) => { await mouse('mouseMoved', x, y); await mouse('mousePressed', x, y); await sleep(70); await mouse('mouseReleased', x, y); await sleep(500); };
        let told = 0;
        while (!seen.some(l => l.includes(text)) && Date.now() < stop) {
          const asks = seen.slice(told).some(l => l.includes('SMOKE:BATTLE_PROMPT'));
          told = seen.length;
          if (asks) { await click(830, 530); await sleep(2500); continue; }
          await click(640, 432);  // an event, if there is one; Enter then closes the report or ends the turn
          await key('Enter', 'keyDown'); await key('Enter', 'keyUp');
          await sleep(2500);
        }
        if (!seen.some(l => l.includes(text))) { errors++; console.log('[play] never seen:', text); }
      }
      else if (cmd === 'shot') await shot(arg || 'step');
      else if (cmd === 'click') {
        await mouse('mouseMoved', n[0], n[1]);
        await mouse('mousePressed', n[0], n[1]);
        await sleep(90);
        await mouse('mouseReleased', n[0], n[1]);
        await sleep(150);
      } else if (cmd === 'tap' || cmd === 'hold1') {
        await fingers('touchStart', [n[0], n[1]]);
        await sleep(cmd === 'tap' ? 80 : n[2] * 1000);
        if (cmd === 'hold1' && n.length > 3) await shot(arg.split(',')[3]);  // while the finger is down
        await fingers('touchEnd');
        await sleep(150);
      } else if (cmd === 'follow') {
        // follow:all goes on until the tutorial is over; follow:all,<prefix> also takes a picture of every step
        const [count, prefix] = arg.split(',');
        let step;
        for (let k = 0; k < (count === 'all' ? 45 : n[0] || 1); k++) {
          if (seen.some(l => l.includes('SMOKE:TUTORIAL done'))) break;
          const stop = Date.now() + 25000; // software rendering gives 3-5 frames a second
          const last = () => { for (let i = seen.length - 1; i >= followed; i--) if (seen[i].includes('SMOKE:GUIDE ')) return seen[i]; };
          while (!last() && Date.now() < stop) await sleep(100);
          const m = /SMOKE:GUIDE (\S+) (\S+) (\S+) (\S+)/.exec(last() || '');
          if (!m) { errors++; silent = true; console.log('[follow] the adviser is silent'); await shot('silent'); break; }
          if (prefix && m[1] !== step) await shot(prefix + (step = m[1]));
          followed = seen.length;
          const x = m[2] * VW, y = m[3] * VH, button = m[4];
          if (opt.touch) {
            await fingers('touchStart', [x, y]); await sleep(80); await fingers('touchEnd');
          } else {
            await mouse('mouseMoved', x, y); await mouse('mousePressed', x, y, button); await sleep(90); await mouse('mouseReleased', x, y, button);
          }
          await sleep(150);
        }
      } else if (cmd === 'swipe') {
        await fingers('touchStart', [n[0], n[1]]);
        for (let k = 1; k <= 10; k++) { await sleep(30); await fingers('touchMove', [n[0] + (n[2] - n[0]) * k / 10, n[1] + (n[3] - n[1]) * k / 10]); }
        await fingers('touchEnd');
        await sleep(150);
      } else if (cmd === 'pinch') {
        const at = d => [[n[0] - d / 2, n[1]], [n[0] + d / 2, n[1]]];
        await fingers('touchStart', ...at(n[2]));
        for (let k = 1; k <= 10; k++) { await sleep(30); await fingers('touchMove', ...at(n[2] + (n[3] - n[2]) * k / 10)); }
        await fingers('touchEnd');
        await sleep(150);
      } else if (cmd === 'size') {   // size:390x844 turns the page into another screen on the way
        [VW, VH] = arg.split('x').map(Number);
        await cdp('Emulation.setDeviceMetricsOverride', { width: VW, height: VH, deviceScaleFactor: Number(opt.dpr) || 1, mobile: !!opt.touch });
        await sleep(600);
      } else if (cmd === 'wheel') {
        await mouse('mouseMoved', n[0], n[1], 'none');
        await cdp('Input.dispatchMouseEvent', { type: 'mouseWheel', x: n[0], y: n[1], deltaX: 0, deltaY: n[2] });
        await sleep(150);
      } else if (cmd === 'rclick') {
        await mouse('mouseMoved', n[0], n[1]);
        await mouse('mousePressed', n[0], n[1], 'right');
        await sleep(90);
        await mouse('mouseReleased', n[0], n[1], 'right');
        await sleep(150);
      } else if (cmd === 'keydown' || cmd === 'keyup') {
        await key(arg, cmd === 'keydown' ? 'keyDown' : 'keyUp'); await sleep(120);
      } else if (cmd === 'dclick' || cmd === 'rdclick' || cmd === 'dtap') {
        const btn = cmd === 'rdclick' ? 'right' : 'left';
        if (cmd !== 'dtap') await mouse('mouseMoved', n[0], n[1], 'none');
        for (let k = 0; k < 2; k++) {
          if (cmd === 'dtap') { await fingers('touchStart', [n[0], n[1]]); await sleep(50); await fingers('touchEnd'); }
          else { await mouse('mousePressed', n[0], n[1], btn); await sleep(50); await mouse('mouseReleased', n[0], n[1], btn); }
          await sleep(60);
        }
        await sleep(100);
      } else if (cmd === 'drag' || cmd === 'rdrag' || cmd === 'mdrag') {
        const btn = { drag: 'left', rdrag: 'right', mdrag: 'middle' }[cmd];
        await mouse('mouseMoved', n[0], n[1], 'none');
        await mouse('mousePressed', n[0], n[1], btn);
        for (let k = 1; k <= 10; k++) {
          await sleep(30);
          await mouse('mouseMoved', n[0] + (n[2] - n[0]) * k / 10, n[1] + (n[3] - n[1]) * k / 10, btn);
        }
        await sleep(120);
        if (arg.split(',')[4]) await shot(arg.split(',')[4]);  // while the button is down
        await mouse('mouseReleased', n[2], n[3], btn);
        await sleep(150);
      } else if (cmd === 'press') {
        await mouse('mouseMoved', n[0], n[1]);
        await mouse('mousePressed', n[0], n[1]);
        await sleep(120);
      } else if (cmd === 'move') {
        await mouse('mouseMoved', n[0], n[1]);
        await sleep(120);
      } else if (cmd === 'release') {
        await mouse('mouseReleased', n[0], n[1]);
        await sleep(150);
      } else if (cmd === 'key') {
        await key(arg, 'keyDown'); await sleep(60); await key(arg, 'keyUp'); await sleep(120);
      } else if (cmd === 'hold') {
        const [k, secs] = arg.split(',');
        await key(k, 'keyDown'); await sleep(Number(secs) * 1000); await key(k, 'keyUp');
      } else if (cmd === 'fps') {
        const ms = Number(arg) || 2000;
        const v = await evalJs(`new Promise(resolve => { let n = 0; const t0 = performance.now(); function f(){ n++; if (performance.now() - t0 < ${ms}) requestAnimationFrame(f); else resolve(n / ((performance.now() - t0) / 1000)); } requestAnimationFrame(f); })`);
        console.log('fps:', typeof v === 'number' ? v.toFixed(1) : v);
      } else if (cmd === 'profile') {
        // where the main thread spends its time: the functions with the largest share
        await cdp('Profiler.enable');
        await cdp('Profiler.start');
        await sleep((n[0] || 3) * 1000);
        const { profile } = await cdp('Profiler.stop');
        const own = new Map();
        const byId = new Map(profile.nodes.map(x => [x.id, x]));
        let all = 0;
        profile.samples.forEach((id, k) => {
          const f = byId.get(id).callFrame, dt = profile.timeDeltas[k];
          all += dt;
          const name = `${f.functionName || '(anonymous)'}:${f.lineNumber}`;
          own.set(name, (own.get(name) || 0) + dt);
        });
        for (const [name, t] of [...own].sort((a, b) => b[1] - a[1]).slice(0, 18)) console.log(`profile ${(t / all * 100).toFixed(1).padStart(5)}% ${name}`);
      } else if (cmd === 'screencast') {
        const [name, secs] = arg.split(',');
        screencast = { name: name || 'cast', n: 0 };
        await cdp('Page.startScreencast', { format: 'jpeg', quality: 82, maxWidth: VW, maxHeight: VH, everyNthFrame: 1 });
        await sleep((Number(secs) || 4) * 1000);
        await cdp('Page.stopScreencast');
        console.log('screencast:', screencast.name, screencast.n, 'frames');
        screencast = null;
      } else if (cmd === 'startcast') {
        screencast = { name: arg || 'cast', n: 0 };
        await cdp('Page.startScreencast', { format: 'jpeg', quality: 82, maxWidth: VW, maxHeight: VH, everyNthFrame: 1 });
        console.log('screencast: start', screencast.name);
      } else if (cmd === 'stopcast') {
        await cdp('Page.stopScreencast');
        if (screencast) console.log('screencast:', screencast.name, screencast.n, 'frames');
        screencast = null;
      } else if (cmd === 'hide') console.log('visibility:', await setHidden(true));
      else if (cmd === 'show') console.log('visibility:', await setHidden(false));
      else if (cmd === 'js') console.log(`js ${arg} =>`, JSON.stringify(await evalJs(arg)));
      else console.error('unknown step', step);
    }
  }
  console.log(`Lua/JS errors: ${errors}`);
  ws.close();
  killBrowser();
  srv.close();
  await sleep(500);
  try { fs.rmSync(userData, { recursive: true, force: true }); } catch {}
  process.exit(errors ? 1 : 0);
});
