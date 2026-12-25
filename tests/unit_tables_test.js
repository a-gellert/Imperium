// Every regiment that shoots, rides or is no ordinary foot must be known to the battle screen: how it looks
// (WEAPON in battle.lua) and what it can be told (ARM in deploy.lua). Run: node tests/unit_tables_test.js
const fs = require('fs'), path = require('path');
const root = path.join(__dirname, '..');
const table = (file, name) => {
  const text = fs.readFileSync(path.join(root, 'clients/defold/lua/screens', file), 'utf8');
  const from = text.indexOf('local ' + name + ' = {');
  return Object.fromEntries([...text.slice(from, text.indexOf('}', from)).matchAll(/(\w+) = "(\w+)"/g)].map(m => [m[1], m[2]]));
};
const weapon = table('battle.lua', 'WEAPON'), arm = table('deploy.lua', 'ARM');
const want = { slingers: 'shot', archers: 'shot', javelins: 'shot', horse_archers: 'horseshot', light_cavalry: 'horse', heavy_cavalry: 'horse', chariots: 'horse', elephants: 'beast', dogs: 'beast', ballista: 'engine' };
const bad = [];
for (const dir of fs.readdirSync(path.join(root, 'content/scenarios'))) {
  const units = JSON.parse(fs.readFileSync(path.join(root, 'content/scenarios', dir, dir + '.json'), 'utf8')).unit_types || {};
  for (const [id, u] of Object.entries(units)) {
    const name = id.replace(/^\w+:/, ''), right = want[u.tactics_role];
    if (!weapon[name]) bad.push(`${dir}: ${name} has no picture`);
    if (right && arm[name] !== right) bad.push(`${dir}: ${name} is ${arm[name] || 'foot'}, should be ${right}`);
  }
}
console.log(bad.length ? bad.join('\n') : 'Unit tables OK');
process.exit(bad.length ? 1 : 0);
