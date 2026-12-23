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
console.log(bad ? `Ошибок: ${bad}` : `OK, файлов: ${files}`);
process.exit(bad ? 1 : 0);
