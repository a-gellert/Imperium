#!/usr/bin/env node
// Batch playtest for the big campaign: plays many seeds with the simulator, records every game
// and writes summary tables (Markdown) plus an optional per-game CSV.
//
//   node tools/balance/playtest.js [--seeds 1000] [--seed-start 1] [--jobs 7]
//        [--player rome|samnium|...|rotate] [--style passive|<ai_style>] [--scenario italy_slice]
//        [--csv out/playtest/balance_1000.csv] [--md docs/BALANCE_1000.md]
//
// Rotate the player slot across seeds to spread the effects of player elimination and
// AI diplomacy. Each country keeps its own style. --rome is the legacy Rome-only option.
'use strict';
const fs = require('fs');
const os = require('os');
const path = require('path');
const { execFile } = require('child_process');

const ROOT = path.resolve(__dirname, '..', '..');
const args = process.argv.slice(2);
const flag = (name, def) => (args.includes(name) ? args[args.indexOf(name) + 1] : def);

const seeds = Number(flag('--seeds', 1000));
const seedStart = Number(flag('--seed-start', 1));
const jobs = Math.max(1, Number(flag('--jobs', Math.max(1, Math.min(6, os.cpus().length - 4)))));
const scenarioName = flag('--scenario', 'italy_slice');
const csvPath = flag('--csv', '');
const mdPath = flag('--md', '');
const exe = [flag('--exe', ''), path.join(ROOT, 'out/dev/simulator.exe'), path.join(ROOT, 'out/dev/simulator'),
  path.join(ROOT, 'out/dev-msvc/simulator.exe')].find((p) => p && fs.existsSync(p));
if (!exe) throw new Error('simulator is not built (out/dev or out/dev-msvc)');
if (!Number.isInteger(seeds) || seeds < 1) throw new Error('invalid --seeds');
if (!Number.isInteger(seedStart) || seedStart < 0) throw new Error('invalid --seed-start');
if (!Number.isInteger(jobs)) throw new Error('invalid --jobs');

const scenario = JSON.parse(fs.readFileSync(path.join(ROOT, 'content/scenarios', scenarioName, `${scenarioName}.json`), 'utf8'));
const keys = scenario.countries.map((c) => c.key);
const great = scenario.countries.filter((c) => !c.minor).map((c) => c.key);  // small states are only listed
const seasons = Number(scenario.victory.seasons);
const original = scenario.countries.find((c) => c.player);
if (!original) throw new Error('scenario has no player country');
const player = flag('--player', original.key);
const rotate = player === 'rotate';
if (!rotate && !great.includes(player)) throw new Error('unknown --player');
if (player !== original.key && scenario.victory.mode !== 'glory') throw new Error('fixed player scenario');
if (args.includes('--rome') && (player !== 'rome' || args.includes('--style'))) {
  throw new Error('--rome is for Rome only, use --player and --style');
}
const style = flag('--style', flag('--rome', 'default'));
if (rotate && style !== 'default') throw new Error('rotation uses native styles');
if (style !== 'default' && style !== 'passive' && !(scenario.ai_styles || []).some(s => s.key === style)) {
  throw new Error('unknown --style');
}
const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'playtest-'));
process.on('exit', () => fs.rmSync(tmpDir, { recursive: true, force: true }));
const files = new Map();
for (const key of rotate ? great : [player]) {
  const countries = scenario.countries.map(c => ({ ...c, player: c.key === key }));
  const chosen = countries.find(c => c.player);
  if (style !== 'default' && style !== 'passive') chosen.ai_style = style;
  const file = path.join(tmpDir, `scenario-${files.size}.json`);
  fs.writeFileSync(file, JSON.stringify({ ...scenario, countries, autoplay: style !== 'passive',
    victory: { ...scenario.victory, player_country: key, original_capital: chosen.capital } }));
  files.set(key, file);
}

const num = (s) => Number(s);
const list = (s) => (s ? s.split(',').filter(Boolean) : []);

function parseGame(seed, text) {
  const g = {
    seed, keys,
    finished: false, seasons_played: 0, season: 0, checksum: '',
    winner: 'none', winner_id: 0, reason: 'none',
    countries: {}, events: {}, troops: {}, reforms: {}, traits: {}, governments: {}, laws: {},
  };
  const head = text.match(/^scenario=(\S+) seed=(\d+) seasons_played=(\d+) season=(\d+) phase=(\S+) finished=(\d+) checksum=(0x[0-9a-f]+)/m);
  if (!head) throw new Error(`seed ${seed}: cannot parse simulator header`);
  if (Number(head[2]) !== seed) throw new Error(`seed ${seed}: mismatched simulator seed`);
  g.finished = head[6] === '1';
  g.seasons_played = num(head[3]);
  g.season = num(head[4]);
  g.checksum = head[7];
  for (const k of keys) {
    g.countries[k] = {
      key: k, glory: 0, land: 0, gold: 0, grain: 0, recruits: 0, influence: 0, crisis: false, eliminated: false,
      levels: 0, prosperity: 0, loyalty: 0, piety: 0, research: 0, reforms: 0, realm_gold: 0, realm_grain: 0,
      concord: 0, people: 0, ambitions: 0, authority: 0, leads: 0, fame: 0, earned: 0, traits: 0,
      regiments: 0, overmind: 0, coalition: 0, tribute: 0, feared: 0, debt: 0, occupied: 0, famine: 0,
    };
  }
  const seen = new Set();
  for (const m of text.matchAll(/^  country (\w+): gold=(-?[\d.]+) grain=(-?[\d.]+) recruits=(\d+) influence=(\d+) glory=(-?\d+)(.*)$/gm)) {
    const c = g.countries[m[1]];
    if (!c) continue;
    seen.add(m[1]);
    c.gold = num(m[2]); c.grain = num(m[3]); c.recruits = num(m[4]); c.influence = num(m[5]); c.glory = num(m[6]);
    c.crisis = /CRISIS/.test(m[7]); c.eliminated = /ELIMINATED/.test(m[7]);
  }
  if (seen.size !== keys.length) throw new Error(`seed ${seed}: incomplete country statistics`);
  for (const m of text.matchAll(/^  province \w+: owner=(\d+) controller=(\d+) .*$/gm)) {
    const c = g.countries[keys[num(m[1]) - 1]];
    if (c) {
      c.land++;
      if (m[0].includes(' FAMINE')) c.famine++;
    }
    if (m[1] !== m[2]) {
      const ctrl = g.countries[keys[num(m[2]) - 1]];
      if (ctrl) ctrl.occupied++;
    }
  }
  if (keys.reduce((n, k) => n + g.countries[k].land, 0) !== scenario.provinces.length) {
    throw new Error(`seed ${seed}: inconsistent province counts`);
  }
  for (const m of text.matchAll(/^  realm (\w+): levels=(\d+) prosperity=(\d+) loyalty=(\d+) piety=(\d+) gold=(-?[\d.]+) .* grain=(-?[\d.]+) research=(\d+) reforms=(\S*)/gm)) {
    const c = g.countries[m[1]];
    if (!c) continue;
    c.levels = num(m[2]); c.prosperity = num(m[3]); c.loyalty = num(m[4]); c.piety = num(m[5]);
    c.realm_gold = num(m[6]); c.realm_grain = num(m[7]); c.research = num(m[8]);
    const r = list(m[9]);
    c.reforms = r.length;
    for (const x of r) g.reforms[x] = (g.reforms[x] || 0) + 1;
  }
  for (const m of text.matchAll(/^  politics (\w+): concord=(\d+) people=(\d+) .* ambitions=(\S*)/gm)) {
    const c = g.countries[m[1]];
    if (!c) continue;
    c.concord = num(m[2]); c.people = num(m[3]); c.ambitions = list(m[4]).length;
  }
  for (const m of text.matchAll(/^  laws (\w+): government=(\w+) (.*) debt=(-?[\d.]+)/gm)) {
    const c = g.countries[m[1]];
    if (!c) continue;
    g.governments[m[2]] = (g.governments[m[2]] || 0) + 1;
    c.debt = num(m[4]);
    for (const l of m[3].trim().split(/\s+/)) {
      if (!l) continue;
      g.laws[l] = (g.laws[l] || 0) + 1;
    }
  }
  for (const m of text.matchAll(/^  leaders (\w+): authority=(\d+) leads=(\d+) fame=(-?\d+) earned=(\d+) traits=(\S*)/gm)) {
    const c = g.countries[m[1]];
    if (!c) continue;
    c.authority = num(m[2]); c.leads = num(m[3]); c.fame = num(m[4]); c.earned = num(m[5]);
    const ts = list(m[6]);
    c.traits = ts.length;
    for (const t of ts) g.traits[t] = (g.traits[t] || 0) + 1;
  }
  for (const m of text.matchAll(/^  troops (\w+):(.*)$/gm)) {
    const c = g.countries[m[1]];
    let total = 0;
    for (const t of m[2].matchAll(/(\w+)=(\d+)/g)) {
      const n = num(t[2]);
      total += n;
      g.troops[t[1]] = (g.troops[t[1]] || 0) + n;
    }
    if (c) c.regiments = total;
  }
  for (const m of text.matchAll(/^  diplomacy (\w+): overlord=(\d+) coalition=(\d+) tribute=(-?[\d.]+) fears_us=(\d+) feared=(\d+)/gm)) {
    const c = g.countries[m[1]];
    if (!c) continue;
    c.overlord = num(m[2]); c.coalition = num(m[3]); c.tribute = num(m[4]);
    c.fears_us = num(m[5]); c.feared = num(m[6]);
  }
  const ev = text.match(/^  events(.*)$/m);
  if (ev) for (const m of ev[1].matchAll(/(\w+)=(\d+)/g)) g.events[m[1]] = num(m[2]);
  const win = text.match(/^  result winner_country=(\d+) reason=(\w+)/m);
  if (win) {
    g.winner_id = num(win[1]);
    g.winner = keys[g.winner_id - 1] || 'none';
    g.reason = win[2];
  }
  if (g.finished && g.winner === 'none') throw new Error(`seed ${seed}: finished without a known winner`);
  return g;
}

const play = (seed) => new Promise((resolve, reject) => {
  const slot = rotate ? great[(seed - seedStart) % great.length] : player;
  execFile(exe, ['--scenario', scenarioName, '--scenario-file', files.get(slot), '--seed', String(seed),
    '--seasons', String(seasons)], { cwd: ROOT, maxBuffer: 1 << 26 }, (err, stdout, stderr) => {
    if (err) return reject(new Error(`seed ${seed}: ${stderr || err.message}`));
    try { resolve({ ...parseGame(seed, stdout), player: slot }); } catch (e) { reject(e); }
  });
});

const fmt = (v, digits = 1) => (Number.isFinite(v) ? v.toFixed(digits) : '-');
const pct = (part, whole) => (whole ? (100 * part / whole).toFixed(1) + '%' : '-');

(async () => {
  const started = Date.now();
  const games = new Array(seeds);
  let next = 0, done = 0, lastLog = Date.now();
  const worker = async () => {
    while (true) {
      const i = next++;
      if (i >= seeds) return;
      games[i] = await play(seedStart + i);
      done++;
      if (Date.now() - lastLog > 15000 || done === seeds) {
        lastLog = Date.now();
        const rate = done / ((Date.now() - started) / 1000);
        process.stderr.write(`  ${done}/${seeds} games (${rate.toFixed(1)}/s, eta ${Math.max(0, Math.round((seeds - done) / rate))}s)\n`);
      }
    }
  };
  await Promise.all(Array.from({ length: Math.min(jobs, seeds) }, worker));
  const elapsed = (Date.now() - started) / 1000;

  // Aggregates.
  const emptyStat = (key) => ({
    key, wins: 0, winsGlory: 0, winsEarly: 0, winsElim: 0, winsOther: 0, glory: 0, best: 0, worst: Infinity, land: 0, gold: 0,
    levels: 0, prosperity: 0, concord: 0, authority: 0, regiments: 0, eliminated: 0, out: 0, crisis: 0,
    reforms: 0, laws: 0, ambitions: 0, traits: 0,
  });
  const stat = Object.fromEntries(keys.map((k) => [k, emptyStat(k)]));
  const reasons = {}, events = {}, troops = {}, refinements = {}, governments = {}, laws = {}, traits = {};
  let ties = 0, unfinished = 0, earlyCount = 0, seasonsSum = 0, seasonsMin = Infinity, seasonsMax = 0;
  const checksums = new Set();
  for (const g of games) {
    checksums.add(g.checksum);
    if (!g.finished) unfinished++;
    seasonsSum += g.seasons_played;
    seasonsMin = Math.min(seasonsMin, g.seasons_played);
    seasonsMax = Math.max(seasonsMax, g.seasons_played);
    if (g.reason === 'early_victory') earlyCount++;
    reasons[g.reason] = (reasons[g.reason] || 0) + 1;
    const glories = [];
    for (const k of keys) {
      const c = g.countries[k], s = stat[k];
      if (!c.eliminated) glories.push(c.glory);
      s.glory += c.glory; s.best = Math.max(s.best, c.glory); s.worst = Math.min(s.worst, c.glory);
      s.land += c.land; s.gold += c.gold; s.levels += c.levels; s.prosperity += c.prosperity;
      s.concord += c.concord; s.authority += c.authority; s.regiments += c.regiments;
      s.reforms += c.reforms; s.ambitions += c.ambitions; s.traits += c.traits;
      if (c.eliminated) s.eliminated++;
      if (!c.land) s.out++;
      if (c.crisis) s.crisis++;
      s.laws += c.debt ? 1 : 0;
    }
    glories.sort((a, b) => b - a);
    if (g.reason === 'glory' && glories.length > 1 && glories[0] === glories[1]) ties++;
    const w = stat[g.winner];
    if (w) {
      w.wins++;
      if (g.reason === 'glory') w.winsGlory++;
      else if (g.reason === 'early_victory') w.winsEarly++;
      else if (g.reason === 'elimination') w.winsElim++;
      else w.winsOther++;
    }
    for (const [k, v] of Object.entries(g.events)) events[k] = (events[k] || 0) + v;
    for (const [k, v] of Object.entries(g.troops)) troops[k] = (troops[k] || 0) + v;
    for (const [k, v] of Object.entries(g.reforms)) refinements[k] = (refinements[k] || 0) + v;
    for (const [k, v] of Object.entries(g.governments)) governments[k] = (governments[k] || 0) + v;
    for (const [k, v] of Object.entries(g.laws)) laws[k] = (laws[k] || 0) + v;
    for (const [k, v] of Object.entries(g.traits)) traits[k] = (traits[k] || 0) + v;
  }
  const avg = (v) => v / seeds;

  // Console summary keeps the old balance.js style and adds the extra averages.
  console.log(`${scenarioName}, ${seeds} seeds (${seedStart}..${seedStart + seeds - 1}), player: ${player}, style: ${style}, ${seasons} seasons, ${jobs} jobs, ${elapsed.toFixed(1)}s`);
  console.log(`ends: ${JSON.stringify(reasons)}; ties for the first place: ${ties}; unfinished: ${unfinished}; unique checksums: ${checksums.size}`);
  console.log('country      wins  win%   glory  best  land   gold  levels  reforms  prosperity  concord  authority  regiments  eliminated');
  for (const k of keys) {
    const s = stat[k];
    console.log(`${k.padEnd(12)}${String(s.wins).padStart(4)} ${pct(s.wins, seeds).padStart(5)}  ${fmt(avg(s.glory)).padStart(5)} ${String(s.best).padStart(5)} ${fmt(avg(s.land)).padStart(5)} ${fmt(avg(s.gold)).padStart(6)}  ${fmt(avg(s.levels)).padStart(5)}   ${fmt(avg(s.reforms)).padStart(5)}       ${fmt(avg(s.prosperity)).padStart(5)}   ${fmt(avg(s.concord)).padStart(5)}     ${fmt(avg(s.authority)).padStart(5)}      ${fmt(avg(s.regiments)).padStart(5)} ${String(s.eliminated).padStart(6)}`);
  }

  // Per-game CSV.
  if (csvPath) {
    const cols = ['seed', 'winner', 'reason', 'seasons_played', 'checksum', 'player'];
    for (const k of keys) for (const f of ['glory', 'land', 'gold', 'levels', 'prosperity', 'concord', 'authority', 'regiments', 'reforms', 'eliminated']) cols.push(`${k}_${f}`);
    const esc = (v) => { const s = String(v); return /[",\n]/.test(s) ? `"${s.replace(/"/g, '""')}"` : s; };
    const lines = [cols.join(',')];
    for (const g of games) {
      const row = [g.seed, g.winner, g.reason, g.seasons_played, g.checksum, g.player];
      for (const k of keys) for (const f of ['glory', 'land', 'gold', 'levels', 'prosperity', 'concord', 'authority', 'regiments', 'reforms', 'eliminated']) row.push(g.countries[k][f] ? (f === 'eliminated' ? 1 : g.countries[k][f]) : 0);
      lines.push(row.map(esc).join(','));
    }
    const abs = path.resolve(ROOT, csvPath);
    fs.mkdirSync(path.dirname(abs), { recursive: true });
    fs.writeFileSync(abs, lines.join('\n') + '\n');
    console.log(`csv: ${abs}`);
  }

  // Markdown report.
  if (mdPath) {
    const md = [];
    const date = new Date().toISOString().slice(0, 10);
    md.push(`# Плейтест: ${seeds} партий (\`${scenarioName}\`)`, '');
    md.push(`Дата: ${date}. Сценарий: \`content/scenarios/${scenarioName}/${scenarioName}.json\` ` +
      `(${(scenario.provinces || []).length} провинций, ${keys.length} стран, ${seasons} сезонов, победа по славе/ранняя победа). ` +
      `Зёрна ${seedStart}..${seedStart + seeds - 1}, страна игрока — \`${player}\`, стиль — \`${style}\`, ` +
      `потоков: ${jobs}. Время прогона: ${elapsed.toFixed(1)} с (${(seeds / elapsed).toFixed(1)} партий/с).`, '');
    md.push(`Воспроизведение: \`node tools/balance/playtest.js --scenario ${scenarioName} --seeds ${seeds} --seed-start ${seedStart} --player ${player} --style ${style} --jobs ${jobs}\` ` +
      `(бинарник \`simulator\`, ${seasons} сезонов).`, '');
    md.push('## Сводка', '');
    md.push('| Показатель | Значение |', '|---|---|');
    md.push(`| Партий сыграно | ${seeds} |`);
    md.push(`| Завершено (\`finished=1\`) | ${seeds - unfinished} |`);
    md.push(`| Незавершённых | ${unfinished} |`);
    md.push(`| Досрочных побед (\`early_victory\`) | ${earlyCount} (${pct(earlyCount, seeds)}) |`);
    md.push(`| Побед по славе (\`glory\`) | ${reasons.glory || 0} (${pct(reasons.glory || 0, seeds)}) |`);
    md.push(`| Досрочное завершение — исключение игрока (\`elimination\`) | ${reasons.elimination || 0} (${pct(reasons.elimination || 0, seeds)}) |`);
    md.push(`| Сезонов сыграно: среднее / мин / макс | ${fmt(seasonsSum / seeds)} / ${seasonsMin} / ${seasonsMax} |`);
    md.push(`| Ничьих за первое место по славе | ${ties} |`);
    md.push(`| Уникальных контрольных сумм | ${checksums.size} из ${seeds} |`);
    md.push(`| Ошибок симулятора | 0 |`);
    md.push('');
    md.push('## Итоги по странам', '');
    md.push(`| Страна | Победы | Доля побед | Победы по славе | Досрочные победы | Победы по исключению | Ср. слава | Макс. слава | Ср. земель (из ${(scenario.provinces || []).length}) | Ср. казна | Ср. уровни построек | Ср. процветание | Ср. согласие | Ср. авторитет | Ср. полков | Исключена (партий) |`);
    md.push('|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|');
    for (const k of keys) {
      const s = stat[k];
      md.push(`| ${k} | ${s.wins} | ${pct(s.wins, seeds)} | ${s.winsGlory} | ${s.winsEarly} | ${s.winsElim} | ${fmt(avg(s.glory))} | ${s.best} | ${fmt(avg(s.land))} | ${fmt(avg(s.gold))} | ${fmt(avg(s.levels))} | ${fmt(avg(s.prosperity))} | ${fmt(avg(s.concord))} | ${fmt(avg(s.authority))} | ${fmt(avg(s.regiments))} | ${s.eliminated} |`);
    }
    md.push('');
    md.push('Победа по исключению (`elimination`) засчитывается лидеру по славе, когда страна-игрок теряет все провинции;');
    md.push(`досрочная победа (\`early_victory\`) — ${Math.ceil(2 * great.length / 3)} из ${great.length} региональных столиц 8 сезонов подряд.`);
    if (rotate) md.push(`Страны по очереди занимали место игрока. Порядок — ${great.join(', ')}.`);
    md.push('');
    md.push('## Частота событий (всего за прогон)', '');
    md.push('| Событие | Всего | На партию |', '|---|---:|---:|');
    for (const [k, v] of Object.entries(events).sort((a, b) => b[1] - a[1])) md.push(`| ${k} | ${v} | ${fmt(v / seeds)} |`);
    md.push('');
    md.push('## Полки в конце партии (в среднем на партию)', '');
    md.push('| Полк | Полков на партию |', '|---|---:|');
    for (const [k, v] of Object.entries(troops).sort((a, b) => b[1] - a[1])) md.push(`| ${k} | ${fmt(v / seeds)} |`);
    md.push('');
    md.push('## Реформы, строй и законы (доля стран-партий, %)', '');
    md.push('| Реформа | Доля |', '|---|---:|');
    for (const [k, v] of Object.entries(refinements).sort((a, b) => b[1] - a[1])) md.push(`| ${k} | ${(100 * v / (seeds * keys.length)).toFixed(1)}% |`);
    md.push('');
    md.push('| Строй в конце | Стран-партий |', '|---|---:|');
    for (const [k, v] of Object.entries(governments).sort((a, b) => b[1] - a[1])) md.push(`| ${k} | ${v} |`);
    md.push('');
    md.push('| Закон (вариант) в конце | Стран-партий |', '|---|---:|');
    for (const [k, v] of Object.entries(laws).sort((a, b) => b[1] - a[1])) md.push(`| ${k} | ${v} |`);
    md.push('');
    md.push('## Дополнительные черты персонажей в конце (без первой черты каждого)', '');
    md.push('| Черта | Всего |', '|---|---:|');
    for (const [k, v] of Object.entries(traits).sort((a, b) => b[1] - a[1])) md.push(`| ${k} | ${v} |`);
    md.push('');
    const abs = path.resolve(ROOT, mdPath);
    fs.mkdirSync(path.dirname(abs), { recursive: true });
    fs.writeFileSync(abs, md.join('\n') + '\n');
    console.log(`md: ${abs}`);
  }
})().catch((e) => { console.error(e.message); process.exit(1); });
