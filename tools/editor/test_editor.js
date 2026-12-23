// Проверка ядра редактора на настоящих данных: node tools/editor/test_editor.js
// Файл без правок обязан сохраниться байт в байт, правка — затронуть только своё место, а данные игры — пройти проверки.
const fs = require('fs');
const path = require('path');

const root = path.resolve(__dirname, '..', '..');
const html = fs.readFileSync(path.join(__dirname, 'editor.html'), 'utf8');
const Core = new Function('module', /<script id="core">([\s\S]*?)<\/script>/.exec(html)[1] + ';return Core')({});
for (const m of html.matchAll(/<script>([\s\S]*?)<\/script>/g)) new Function(m[1]);  // только синтаксис

let bad = 0, files = 0;
const ok = (good, what) => { if (!good) { bad++; console.log('FAIL', what); } };
const read = f => fs.readFileSync(path.join(root, f), 'utf8');
const walk = d => fs.readdirSync(path.join(root, d), { withFileTypes: true }).flatMap(e => e.isDirectory() ? walk(d + '/' + e.name) : [d + '/' + e.name]);

for (const f of [...walk('content'), ...walk('clients/defold/data')].filter(x => x.endsWith('.json'))) {
  const text = read(f), data = JSON.parse(text);
  files++;
  ok(Core.serialize(text, Core.clone(data)) === text, 'не совпал без правок: ' + f);
  const keys = Object.keys(data), last = keys[keys.length - 1];
  data.zz_new = { a: [1, 2] };
  if (typeof data[last] === 'string') data[last] += '!';
  ok(Core.eq(Core.parse(Core.serialize(text, data)).v, data), 'правка исказилась: ' + f);
}
for (const [k, f] of [['campaigns', 'clients/defold/lua/campaigns.lua'], ['scenes', 'clients/defold/lua/screens/politics.lua'], ['colours', 'clients/defold/lua/ui/theme.lua']]) {
  const text = read(f), data = Core.lua[k].parse(text);
  ok(Object.keys(data).length > 0, 'таблица не найдена: ' + f);
  ok(Core.lua[k].emit(text, Core.clone(data)) === text, 'не совпал без правок: ' + f);
}
for (const dir of fs.readdirSync(path.join(root, 'content/scenarios'))) {
  const data = JSON.parse(read(`content/scenarios/${dir}/${dir}.json`));
  if (data.format !== 'imperium_campaign/1') continue;
  for (const x of Core.check(data).filter(y => !y.warn)) ok(false, `${dir}: ${x.sec} ${x.id || ''}: ${x.text}`);
}

// Мод: разница двух наборов данных, наложенная на первый, обязана дать второй — и здесь, и в игре (lua/json_tree.lua).
let seed = 7;
const rnd = n => (seed = (seed * 1103515245 + 12345) % 2147483648) % n;
function spoil(v, depth = 0) {  // случайные правки: числа, удаления, новые записи, перестановки
  if (Array.isArray(v)) {
    if (!v.length) return;
    const k = rnd(12);
    if (k === 0) v.splice(rnd(v.length), 1);
    else if (k === 1) v.push(Object.assign(Core.clone(v[rnd(v.length)]), typeof v[0] === 'object' && v[0].key ? { key: 'zz_' + rnd(1e6) } : {}));
    else if (k === 2) v.reverse();
    else if (k === 3 && depth > 2) v.length = 0;
    v.forEach(x => typeof x === 'object' && rnd(3) === 0 && spoil(x, depth + 1));
  } else for (const k of Object.keys(v)) {
    if (k === 'key') continue;
    if (typeof v[k] === 'object') { if (rnd(3)) spoil(v[k], depth + 1); } else if (rnd(25) === 0) delete v[k]; else if (rnd(12) === 0) v[k] = typeof v[k] === 'number' ? rnd(200) - 100 : 'новый "текст"\n' + rnd(99);
  }
  if (!Array.isArray(v) && rnd(20) === 0) v['new_' + rnd(99)] = { a: [], b: {}, c: [1, { d: false }] };
}
const os = require('os'), lua = [process.env.LUAJIT, path.join(root, '..', '_tools', 'luajit', 'luajit-64.exe')].find(p => p && fs.existsSync(p));
const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'imperium_mod_')), jobs = [];
for (const name of Core.PLAYABLE) {
  const text = read(`content/scenarios/${name}/${name}.json`), a = JSON.parse(text);
  ok(Core.same(Core.makePatch(a, Core.clone(a)), {}), 'пустая правка не пуста: ' + name);
  for (let i = 0; i < 6; i++) {
    const b = Core.clone(a), n = jobs.length;
    spoil(b);
    const patch = Core.makePatch(a, b);
    ok(Core.same(Core.applyPatch(Core.clone(a), Core.clone(patch)), b), `мод исказил правку: ${name} ${i}`);
    for (const [k, v] of [['a', a], ['p', patch]]) fs.writeFileSync(path.join(tmp, n + k), JSON.stringify(v));
    jobs.push(b);
  }
  const one = Core.clone(a);
  one.countries[1].gold = 777;
  ok(JSON.stringify(Core.makePatch(a, one)) === JSON.stringify({ countries: [{ key: one.countries[1].key, gold: 777 }] }), 'лишнее в моде: ' + name);
}
if (lua) {
  const run = `package.path = "${root.replace(/\\/g, '/')}/clients/defold/?.lua"
local t = require("lua.json_tree")
for i = 0, ${jobs.length - 1} do
  local function get(k) local f = assert(io.open("${tmp.replace(/\\/g, '/')}/" .. i .. k, "rb")); local s = f:read("*a"); f:close(); return assert(t.decode(s)) end
  local f = assert(io.open("${tmp.replace(/\\/g, '/')}/" .. i .. "r", "wb")); f:write(t.encode(t.merge(get("a"), get("p")))); f:close()
end`;
  fs.writeFileSync(path.join(tmp, 'run.lua'), run);
  const r = require('child_process').spawnSync(lua, [path.join(tmp, 'run.lua')], { encoding: 'utf8' });
  ok(r.status === 0, 'Lua: ' + r.stderr);
  if (r.status === 0) jobs.forEach((b, i) => ok(Core.same(JSON.parse(fs.readFileSync(path.join(tmp, i + 'r'), 'utf8')), b), 'игра наложила мод иначе: ' + i));
} else console.log('LuaJIT не найден: наложение мода в самой игре не проверено (LUAJIT=путь)');
fs.rmSync(tmp, { recursive: true, force: true });
console.log(bad ? `Ошибок: ${bad}` : `OK, файлов: ${files}`);
process.exit(bad ? 1 : 0);
