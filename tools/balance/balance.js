#!/usr/bin/env node
// Balance report for the big campaign: plays many seeds with the simulator and prints who wins,
// how much glory each country gathers and how alive the map is.
//
//   node tools/balance/balance.js [--seeds 24] [--rome passive|<ai_style>] [--scenario italy_slice]
//
// "passive" is the simulator's script (one march in season 1, then no orders); with a style the
// AI rules Rome too (in another scenario: its default player), which shows whether the starting positions are fair.
'use strict';
const fs = require('fs');
const os = require('os');
const path = require('path');
const { execFile } = require('child_process');

const ROOT = path.resolve(__dirname, '..', '..');
const args = process.argv.slice(2);
const flag = (name, def) => (args.includes(name) ? args[args.indexOf(name) + 1] : def);
const seeds = Number(flag('--seeds', 24));
const rome = flag('--rome', 'passive');
const name = flag('--scenario', 'italy_slice');
const exe = [flag('--exe', ''), path.join(ROOT, 'out/dev/simulator.exe'), path.join(ROOT, 'out/dev/simulator')].find((p) => p && fs.existsSync(p));
if (!exe) throw new Error('simulator is not built (out/dev)');

const scenario = JSON.parse(fs.readFileSync(path.join(ROOT, 'content/scenarios', name, `${name}.json`), 'utf8'));
if (rome !== 'passive') {
  scenario.autoplay = true;
  scenario.countries.find((c) => c.player).ai_style = rome;
}
const file = path.join(fs.mkdtempSync(path.join(os.tmpdir(), 'balance-')), `${name}.json`);
fs.writeFileSync(file, JSON.stringify(scenario));

const play = (seed) => new Promise((resolve, reject) => {
  execFile(exe, ['--scenario', name, '--scenario-file', file, '--seed', String(seed), '--seasons', String(scenario.victory.seasons)],
    { maxBuffer: 1 << 26 }, (err, stdout, stderr) => (err ? reject(new Error(`seed ${seed}: ${stderr || err}`)) : resolve(stdout)));
});

(async () => {
  const keys = scenario.countries.map((c) => c.key);
  const stat = Object.fromEntries(keys.map((k) => [k, { wins: 0, glory: 0, best: 0, land: 0, gold: 0, out: 0, levels: 0, reforms: 0, prosperity: 0, concord: 0, ambitions: 0 }]));
  const events = {};
  const authority = {}, traits = {}, troops = {};
  const reasons = {}, governments = {}, laws = {};
  let ties = 0;
  let next = 1;
  const worker = async () => {
    while (next <= seeds) {
      const text = await play(next++);
      const g = [];
      for (const m of text.matchAll(/country (\w+): gold=(-?[\d.]+) .*glory=(\d+)/g)) {
        const s = stat[m[1]];
        s.gold += Number(m[2]); s.glory += Number(m[3]); s.best = Math.max(s.best, Number(m[3])); g.push(Number(m[3]));
      }
      const owned = {};
      for (const m of text.matchAll(/province \w+: owner=(\d+)/g)) owned[m[1]] = (owned[m[1]] || 0) + 1;
      keys.forEach((k, i) => { stat[k].land += owned[i + 1] || 0; if (!owned[i + 1]) stat[k].out++; });
      for (const m of text.matchAll(/realm (\w+): levels=(\d+) prosperity=(\d+) .*reforms=(\S*)/g)) {
        const s = stat[m[1]];
        s.levels += Number(m[2]); s.prosperity += Number(m[3]); s.reforms += m[4] ? m[4].split(',').length : 0;
      }
      for (const m of text.matchAll(/politics (\w+): concord=(\d+) .*ambitions=(\S*)/g)) {
        stat[m[1]].concord += Number(m[2]);
        stat[m[1]].ambitions += m[3] ? m[3].split(',').length : 0;
      }
      for (const m of text.matchAll(/leaders (\w+): authority=(\d+) .*traits=(\S*)/g)) {
        authority[m[1]] = (authority[m[1]] || 0) + Number(m[2]);
        for (const t of m[3].split(',').filter(Boolean)) traits[t] = (traits[t] || 0) + 1;
      }
      for (const m of text.matchAll(/troops \w+:(.*)/g)) for (const t of m[1].matchAll(/(\w+)=(\d+)/g)) troops[t[1]] = (troops[t[1]] || 0) + Number(t[2]);
      for (const m of text.matchAll(/  laws (\w+): government=(\w+) (.*) debt=([\d.]+)/g)) {
        governments[m[2]] = (governments[m[2]] || 0) + 1;
        for (const l of m[3].split(' ')) if (!l.startsWith('constitution')) laws[l] = (laws[l] || 0) + 1;
      }
      g.sort((a, b) => b - a);
      if (g[0] === g[1]) ties++;
      const win = text.match(/winner_country=(\d+) reason=(\w+)/);
      stat[keys[win[1] - 1]].wins++;
      reasons[win[2]] = (reasons[win[2]] || 0) + 1;
      for (const m of text.match(/^  events(.*)$/m)[1].matchAll(/(\w+)=(\d+)/g)) events[m[1]] = (events[m[1]] || 0) + Number(m[2]);
    }
  };
  await Promise.all(Array.from({ length: Math.max(1, Math.min(6, os.cpus().length - 4)) }, worker));
  console.log(`${name}, ${seeds} seeds, player: ${rome}; ends: ${JSON.stringify(reasons)}; ties for the first place: ${ties}`);
  console.log('country      wins  glory  best  land  gold  levels  reforms  prosperity  concord  ambitions  eliminated');
  for (const k of keys) {
    const s = stat[k];
    const avg = (v) => (v / seeds).toFixed(1).padStart(5);
    console.log(`${k.padEnd(12)}${String(s.wins).padStart(4)}  ${avg(s.glory)} ${String(s.best).padStart(5)} ${avg(s.land)} ${avg(s.gold)}  ${avg(s.levels)}    ${avg(s.reforms)}       ${avg(s.prosperity)}    ${avg(s.concord)}      ${avg(s.ambitions)} ${String(s.out).padStart(5)}`);
  }
  if (Object.keys(governments).length) console.log('governments: ' + JSON.stringify(governments) + '; laws (option) at the end: ' + JSON.stringify(laws));
  const listed = (o, by) => Object.entries(o).sort((x, y) => y[1] - x[1]).map(([k, v]) => `${k} ${(v / by).toFixed(1)}`).join(', ');
  if (Object.keys(troops).length) {
    console.log('authority: ' + listed(authority, seeds));
    console.log('regiments at the end, per game: ' + listed(troops, seeds));
    console.log('earned traits at the end, per game: ' + listed(traits, seeds));
  }
  const show = ['battle', 'capture', 'surrender', 'war_declared', 'treaty', 'treaty_white', 'peace_demand', 'peace_sought', 'trade_by', 'alliance_by', 'embassy_by', 'claim_by', 'glory', 'hunger', 'recruit_done', 'rite', 'unrest', 'uprising', 'uprising_crushed', 'civil_strife', 'ambition', 'marriage', 'law_passed', 'loan_repudiated', 'market', 'coalition', 'coalition_joined', 'vassal', 'vassal_released', 'freedom_war', 'pact', 'guarantee', 'gift', 'peace_gold', 'call_to_arms'];
  console.log('per game: ' + show.map((k) => `${k} ${((events[k] || 0) / seeds).toFixed(1)}`).join(', '));
})().catch((e) => { console.error(e.message); process.exit(1); });
