// Every character of the texts must be in the fonts: a missing one is drawn as "~".
// Usage: node tests/font_test.js
const fs = require('fs');
const path = require('path');
const client = path.join(__dirname, '..', 'clients', 'defold');
const locales = path.join(client, 'data', 'locales');
const fonts = path.join(client, 'fonts');

const used = new Map();  // character -> where it is met first
for (const f of fs.readdirSync(locales).filter(f => f.endsWith('.json'))) {
  const strings = JSON.parse(fs.readFileSync(path.join(locales, f), 'utf8'));
  for (const [key, value] of Object.entries(strings)) {
    for (const c of String(value) + String(value).toUpperCase()) if (c > '~' && !used.has(c)) used.set(c, `${f}: ${key}`);
  }
}
let bad = 0;
for (const f of fs.readdirSync(fonts).filter(f => f.endsWith('.font'))) {
  const have = new Set(/^extra_characters: "(.*)"/m.exec(fs.readFileSync(path.join(fonts, f), 'utf8'))[1]);
  for (const [c, where] of used) {
    if (!have.has(c)) { bad++; console.log(`${f}: no "${c}" U+${c.codePointAt(0).toString(16).toUpperCase()} (${where})`); }
  }
}
if (bad) process.exit(1);
console.log(`Fonts OK: ${used.size} characters beyond ASCII`);
