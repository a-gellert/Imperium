#!/usr/bin/env node
// Captures clean 1920x1080 gameplay stills for the Google Play ASO set.
// Drives the built HTML5 bundle through tools/smoke/web_smoke.js (headless Edge/Chrome over CDP)
// and keeps the raw frames in out/store_raw/<lang>/<scene>.png. The ASO frames are rendered
// from them by tools/screenshots/render_aso.js.
//
// Usage:
//   node tools/screenshots/capture_raw.js [--lang=en|ru|all] [--only=map,newgame,...]
//        [--out=out/store_raw] [--bundle=out/defold-web/Imperium] [--jobs=1]
//
// Coordinates in the scene scripts are written for the 1280x720 game plane and scaled by 1.5
// to the 1920x1080 viewport. Language is switched in-game with L so both locales run the
// identical deterministic scenario.

const fs = require('fs');
const path = require('path');
const { spawn } = require('child_process');

const ROOT = path.resolve(__dirname, '..', '..');
const SMOKE = path.join(ROOT, 'tools', 'smoke', 'web_smoke.js');
const args = process.argv.slice(2);
const opt = { lang: 'all', only: '', out: 'out/store_raw', bundle: 'out/defold-web/Imperium', jobs: '1' };
for (const a of args) {
  const m = a.match(/^--(\w+)=(.*)$/);
  if (m) opt[m[1]] = m[2];
}
const BUNDLE = path.resolve(ROOT, opt.bundle);
const OUT = path.resolve(ROOT, opt.out);
if (!fs.existsSync(path.join(BUNDLE, 'index.html'))) {
  console.error('Bundle not found:', BUNDLE, '- run clients/defold/build_web.ps1 first');
  process.exit(2);
}

function findBrowser() {
  if (process.env.SMOKE_BROWSER && fs.existsSync(process.env.SMOKE_BROWSER)) return process.env.SMOKE_BROWSER;
  const cands = [
    'C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe',
    'C:/Program Files/Microsoft/Edge/Application/msedge.exe',
    'C:/Program Files/Google/Chrome/Application/chrome.exe',
    'C:/Program Files (x86)/Google/Chrome/Application/chrome.exe',
  ];
  // Edge stable in this environment lives under EdgeCore/<version>/msedge.exe
  const core = 'C:/Program Files (x86)/Microsoft/EdgeCore';
  if (fs.existsSync(core)) {
    const vers = fs.readdirSync(core).filter(d => /^\d/.test(d)).sort().reverse();
    for (const v of vers) cands.push(`${core}/${v}/msedge.exe`);
  }
  const base = path.join(process.env.LOCALAPPDATA || '', 'ms-playwright');
  if (base && fs.existsSync(base)) {
    for (const d of fs.readdirSync(base)) {
      if (d.startsWith('chromium_headless_shell-')) cands.push(path.join(base, d, 'chrome-headless-shell-win64', 'chrome-headless-shell.exe'));
      if (d.startsWith('chromium-')) cands.push(path.join(base, d, 'chrome-win64', 'chrome.exe'));
    }
  }
  return cands.find(p => fs.existsSync(p));
}

const W = 1280, H = 720, K = 1.5;  // script coordinates -> 1920x1080 pixels
const r = n => Math.round(n * K);
const at = (x, y) => `${r(x)},${r(y)}`;

const layouts = {};
function layout(name) {
  if (!layouts[name]) layouts[name] = JSON.parse(fs.readFileSync(path.join(ROOT, 'clients', 'defold', 'data', 'maps', name + '.json'), 'utf8'));
  return layouts[name];
}
// Same math as Spot in tools/smoke/run_smoke.ps1, in 1280x720 coordinates.
function spot(scenario, key, tokens = 0) {
  const m = layout(scenario);
  const c = m.provinces.find(p => p.key === key).center;
  let x = c[0], y = 56 + c[1];
  if (tokens > 0) {
    x += (1 - (tokens + 1) / 2) * 42 * m.ui_scale;
    y += 34 * m.ui_scale;
  }
  return [Math.trunc(x), Math.trunc(y)];
}
const clickSpot = (scenario, key, tokens = 0) => { const [x, y] = spot(scenario, key, tokens); return `click:${at(x, y)}`; };
const rclickSpot = (scenario, key, tokens = 0) => { const [x, y] = spot(scenario, key, tokens); return `rclick:${at(x, y)}`; };

const W_END = at(1135, 677);
const W_MENU_NEW = at(306, 314);
const W_MENU_CONTINUE = at(306, 244);
const W_START = at(972, 618);
const W_TO_MENU = `key:Escape;wait:0.6;click:${at(640, 517)};wait:1`;
const NEXT_TURN = `click:${W_END};wait:3.5;key:Escape;wait:0.5`;

// Scene scripts. `ru` appends the in-game L toggle right after the menu is ready.
// Each scene lists the shots it saves (name -> web_smoke shot name).
const scenes = {
  // Italy (30 provinces) campaign map with Rome's legion selected: reachable provinces, army card.
  map: {
    seed: 42,
    shots: { map: 'map' },
    steps: [
      'until:SMOKE:READY,60', 'wait:1.5', 'key:S', 'wait:1.6',
      clickSpot('italy_slice', 'capua', 1), 'wait:0.9',
      `move:${at(1100, 610)}`, 'wait:0.6', 'shot:map',
    ],
  },
  // The whole ancient world on the New Game screen (Oikumene) and Italy.
  newgame: {
    seed: 42,
    shots: { newgame_world: 'newgame_world', newgame_italy: 'newgame_italy' },
    steps: [
      'until:SMOKE:READY,60', 'wait:1.4',
      `click:${at(306, 314)}`, 'wait:0.9', 'key:ArrowRight', 'wait:0.9', 'shot:newgame_world',
      'key:ArrowRight', 'wait:0.9', 'shot:newgame_italy',
    ],
  },
  // Realm: reforms tab with a chosen reform, then diplomacy with Tarentum, then the recruit picker.
  realm: {
    seed: 42,
    shots: { realm_reforms: 'realm_reforms', diplomacy: 'diplomacy', recruit: 'recruit' },
    steps: [
      'until:SMOKE:READY,60', 'wait:1.5', 'key:S', 'wait:1.6',
      `click:${at(864, 28)}`, 'wait:0.9', `click:${at(558, 76)}`, 'wait:0.6',
      `click:${at(283, 314)}`, 'wait:0.7', 'shot:realm_reforms',
      'key:Escape', 'wait:0.5',
      `click:${at(1001, 28)}`, 'wait:0.9', `click:${at(231, 358)}`, 'wait:0.8', 'shot:diplomacy',
      'key:Escape', 'wait:0.5',
      'key:E', 'wait:4.8',
      clickSpot('italy_slice', 'roma'), 'wait:0.8',
      `click:${at(251, 421)}`, 'wait:1.0',
      `click:${at(344, 165)}`, 'wait:0.7', `move:${at(1100, 610)}`, 'wait:0.5', 'shot:recruit',
    ],
  },
  // A season played out twice: on the third turn the city event opens with a vase painting.
  event: {
    seed: 42,
    shots: { event: 'event' },
    steps: [
      'until:SMOKE:READY,60', 'wait:1.5', 'key:S', 'wait:1.6',
      'key:E', 'wait:4.6', 'key:E', 'wait:4.6', 'wait:1.5', 'shot:event',
    ],
  },
  // Player-commanded field battle (seed 54): deployment with orders, a route and the formation panel.
  deploy: {
    seed: 54,
    shots: { deploy: 'deploy' },
    steps: [
      'until:SMOKE:READY,60', 'wait:1.5', 'key:S', 'wait:1.5',
      `click:${W_END}`, 'wait:3.2', 'key:Enter', 'wait:2.6',
      `drag:${at(493, 502)},${at(259, 552)}`, 'wait:0.6',
      `click:${at(970, 201)}`, 'wait:0.4', `click:${at(998, 302)}`, 'wait:0.4',
      `click:${at(192, 381)}`, 'wait:0.3', `click:${at(211, 249)}`, 'wait:0.3', `click:${at(286, 173)}`, 'wait:0.5',
      `move:${at(700, 420)}`, 'wait:0.5', 'shot:deploy',
    ],
  },
  // Storm of Aesernia (seed 6): deployment at the wall, the climb and the victory report.
  // This is the storm script of tools/smoke/run_smoke.ps1 with coordinates scaled to 1920x1080.
  siege: {
    seed: 6,
    shots: { siege_deploy: 'siege_deploy', siege_wall: 'siege_wall', siege_gate: 'siege_gate', victory: 'victory' },
    steps: [
      'until:SMOKE:READY,60', 'wait:1.5', 'key:S', 'wait:1.5',
      'key:Tab', 'wait:0.4', `rclick:${at(824, 322)}`, 'wait:0.6', 'key:Enter', 'wait:0.5',
      NEXT_TURN, 'key:Tab', 'wait:0.5',
      `click:${at(174, 346)}`, 'wait:0.5', `click:${W_END}`, 'until:SMOKE:BATTLE_PROMPT,10', 'wait:0.6',
      'key:Enter', 'wait:1.6', `click:${at(341, 534)}`, 'wait:0.5',
      `move:${at(700, 430)}`, 'wait:0.5', 'shot:siege_deploy',
      `click:${at(1090, 677)}`, 'wait:1.1', 'key:Space', 'wait:0.4',
      `click:${at(341, 522)}`, 'wait:0.5', `rclick:${at(200, 262)}`, 'wait:0.5',
      `move:${at(640, 400)}`, 'wait:0.4', 'shot:siege_wall',
      'key:Escape', 'key:Space', `click:${at(1124, 620)}`, 'wait:6.5',
      W_TO_MENU, `click:${W_MENU_CONTINUE}`, 'wait:2.0',
      `click:${at(1124, 620)}`, 'until:SMOKE:SIEGE wall_open,40', 'wait:3.0', 'shot:siege_gate',
      'key:Enter', 'wait:4.2', 'shot:victory', 'key:Enter', 'wait:1.5',
    ],
  },
};

// Optional extra scenes used to pick the final composition.
scenes.city = {
  seed: 42,
  shots: { city: 'city' },
  steps: [
    'until:SMOKE:READY,60', 'wait:1.5', 'key:S', 'wait:1.6',
    clickSpot('italy_slice', 'roma'), 'wait:0.7',
    `click:${at(98, 421)}`, 'wait:0.9', `click:${at(688, 288)}`, 'wait:0.7', 'shot:city',
  ],
};
scenes.worldmap = {
  seed: 42,
  shots: { worldmap: 'worldmap' },
  steps: ['until:SMOKE:READY,60', 'wait:1.4', 'key:O', 'wait:2.2', 'shot:worldmap'],
};
scenes.command = {
  seed: 54,
  shots: { field_action: 'field_action' },
  steps: [
    'until:SMOKE:READY,60', 'wait:1.5', 'key:S', 'wait:1.5',
    `click:${W_END}`, 'wait:3.2', 'key:Enter', 'wait:2.6',
    `click:${at(1090, 677)}`, 'wait:1.6', 'key:Space', 'wait:1.0',
    `drag:${at(340, 470)},${at(800, 625)}`, 'wait:0.4', `rdclick:${at(437, 180)}`, 'wait:0.4', 'shot:field_action',
  ],
};

function buildSteps(scene, lang) {
  const steps = scene.steps.slice();
  if (steps[0].startsWith('until:SMOKE:READY')) {
    steps.splice(1, 0, ...(lang === 'ru' ? ['wait:0.6', 'key:L', 'wait:0.8'] : []));
  }
  return steps.join(';');
}

function runScene(lang, name) {
  return new Promise((resolve, reject) => {
    const scene = scenes[name];
    const dir = path.join(OUT, lang);
    fs.mkdirSync(dir, { recursive: true });
    const steps = buildSteps(scene, lang);
    const smokeArgs = [SMOKE, BUNDLE, dir, '--size=1920x1080', '--lang=en', `--seed=${scene.seed}`, `--steps=${steps}`];
    const child = spawn(process.execPath, smokeArgs, { cwd: ROOT, env: { ...process.env, SMOKE_BROWSER: findBrowser() }, stdio: ['ignore', 'pipe', 'pipe'] });
    let log = '';
    child.stdout.on('data', d => { log += d; process.stdout.write(`[${lang}/${name}] ${d}`); });
    child.stderr.on('data', d => { log += d; process.stderr.write(`[${lang}/${name}] ${d}`); });
    child.on('error', reject);
    child.on('close', code => {
      const ok = code === 0 && /Lua\/JS errors: 0/.test(log);
      // Rename <shot>_1920x1080.png -> <rawName>.png as listed in scene.shots
      const renamed = [];
      for (const [rawName, shotName] of Object.entries(scene.shots)) {
        const from = path.join(dir, `${shotName}_1920x1080.png`);
        const to = path.join(dir, `${rawName}.png`);
        if (fs.existsSync(from)) { fs.copyFileSync(from, to); fs.unlinkSync(from); renamed.push(rawName); }
      }
      if (!ok) return reject(new Error(`${lang}/${name} failed (exit ${code})`));
      resolve(renamed);
    });
  });
}

async function main() {
  const langs = opt.lang === 'all' ? ['en', 'ru'] : [opt.lang];
  const names = (opt.only ? opt.only.split(',') : Object.keys(scenes)).filter(n => n in scenes);
  const jobs = Number(opt.jobs) || 1;
  const queue = [];
  for (const lang of langs) for (const name of names) queue.push([lang, name]);
  const browser = findBrowser();
  if (!browser) { console.error('No Edge/Chrome found; set SMOKE_BROWSER'); process.exit(1); }
  console.log('browser:', browser);
  console.log('bundle: ', BUNDLE);
  console.log('output: ', OUT);
  console.log('capture:', queue.map(q => q.join('/')).join(', '));
  let failed = 0;
  const worker = async () => {
    while (queue.length) {
      const [lang, name] = queue.shift();
      try {
        const renamed = await runScene(lang, name);
        console.log(`ok ${lang}/${name}: ${renamed.join(', ') || '(no shots)'}`);
      } catch (e) {
        failed++;
        console.error('FAILED:', e.message);
      }
    }
  };
  await Promise.all(Array.from({ length: Math.max(1, Math.min(jobs, queue.length)) }, worker));
  if (failed) { console.error(`${failed} scene(s) failed`); process.exit(1); }
  console.log('raw capture done');
}

main().catch(e => { console.error(e); process.exit(1); });
