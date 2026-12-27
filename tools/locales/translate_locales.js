#!/usr/bin/env node
// Builds the non-English locale tables from the English sources.
//
//   node tools/locales/translate_locales.js [--lang=es|pt|de|fr|it|ja|ko|zh|all] [--force=1]
//
// Sources:  clients/defold/data/locales/{client,politics}_en.json and content/base/locales/en.json
// Outputs:  clients/defold/data/locales/{client,politics}_<lang>.json
//           content/base/locales/<lang>.json + clients/defold/data/locales/<lang>.json (staged copy)
//
// The translation goes through the public Google Translate endpoint in batches, with all format
// specifiers, named placeholders, plural slots, newlines and decorative symbols masked so they
// survive untouched. Positional format specifiers become indexed ("%2$d") so a language may
// reorder them in the sentence; l10n.subst / fmt.f resolve indexed specifiers.
// Manual wording lives in tools/locales/overrides.json and is applied last.

const fs = require('fs');
const path = require('path');

const ROOT = path.resolve(__dirname, '..', '..');
const args = process.argv.slice(2);
const opt = { lang: 'all', force: '0' };
for (const a of args) { const m = a.match(/^--(\w+)=(.*)$/); if (m) opt[m[1]] = m[2]; }

const LANGS = {
  es: { tl: 'es', name: 'Español' },
  pt: { tl: 'pt', name: 'Português (Brasil)' },
  de: { tl: 'de', name: 'Deutsch' },
  fr: { tl: 'fr', name: 'Français' },
  it: { tl: 'it', name: 'Italiano' },
  ja: { tl: 'ja', name: '日本語' },
  ko: { tl: 'ko', name: '한국어' },
  zh: { tl: 'zh-CN', name: '简体中文' },
};

// Two-form plural slots ({one|many}); the client picks the first for 1 and the second otherwise.
const PLURALS = {
  es: {
    'turn|turns': 'turno|turnos', 'city|cities': 'ciudad|ciudades', 'point|points': 'punto|puntos',
    'regiment|regiments': 'regimiento|regimientos', 'volley|volleys': 'salva|salvas', 'year|years': 'año|años',
  },
  pt: {
    'turn|turns': 'turno|turnos', 'city|cities': 'cidade|cidades', 'point|points': 'ponto|pontos',
    'regiment|regiments': 'regimento|regimentos', 'volley|volleys': 'salva|salvas', 'year|years': 'ano|anos',
  },
  de: {
    'turn|turns': 'Runde|Runden', 'city|cities': 'Stadt|Städte', 'point|points': 'Punkt|Punkte',
    'regiment|regiments': 'Regiment|Regimenter', 'volley|volleys': 'Salve|Salven', 'year|years': 'Jahr|Jahre',
  },
  fr: {
    'turn|turns': 'tour|tours', 'city|cities': 'ville|villes', 'point|points': 'point|points',
    'regiment|regiments': 'régiment|régiments', 'volley|volleys': 'volée|volées', 'year|years': 'an|ans',
  },
  it: {
    'turn|turns': 'turno|turni', 'city|cities': 'città|città', 'point|points': 'punto|punti',
    'regiment|regiments': 'reggimento|reggimenti', 'volley|volleys': 'salva|salve', 'year|years': 'anno|anni',
  },
  ja: {
    'turn|turns': 'ターン|ターン', 'city|cities': '都市|都市', 'point|points': 'ポイント|ポイント',
    'regiment|regiments': '連隊|連隊', 'volley|volleys': '一斉射撃|一斉射撃', 'year|years': '年|年',
  },
  ko: {
    'turn|turns': '턴|턴', 'city|cities': '도시|도시', 'point|points': '점|점',
    'regiment|regiments': '연대|연대', 'volley|volleys': '일제 사격|일제 사격', 'year|years': '년|년',
  },
  zh: {
    'turn|turns': '回合|回合', 'city|cities': '城市|城市', 'point|points': '点|点',
    'regiment|regiments': '团|团', 'volley|volleys': '齐射|齐射', 'year|years': '年|年',
  },
};

const FILES = [
  { name: 'client', src: 'clients/defold/data/locales/client_en.json', out: l => `clients/defold/data/locales/client_${l}.json` },
  { name: 'politics', src: 'clients/defold/data/locales/politics_en.json', out: l => `clients/defold/data/locales/politics_${l}.json` },
  { name: 'base', src: 'content/base/locales/en.json', out: l => `content/base/locales/${l}.json`, copy: l => `clients/defold/data/locales/${l}.json` },
];

const UP = l => l.toUpperCase();
const decoRe = /[·×→‰−]/g;
const decoIndex = { '·': 0, '×': 1, '→': 2, '‰': 3, '−': 4 };

// Masks everything that must survive translation. Returns template + restore metadata.
function mask(src, lang) {
  const fmt = [], vars = [], plurs = [], decos = [];
  let s = src;
  // Leading/trailing whitespace is significant in a few concatenated tags.
  const lead = (s.match(/^\s+/) || [''])[0], tail = (s.match(/\s+$/) || [''])[0];
  s = s.slice(lead.length, s.length - tail.length);
  // Plural slots first, then named variables.
  s = s.replace(/\{([A-Za-z_][\w]*)\|([^{}]+)\}/g, (m, a) => { plurs.push(m); return `[[P${plurs.length - 1}]]`; });
  s = s.replace(/\{([A-Za-z_]\w*)\}/g, (m, n) => { vars.push(n); return `[[V${vars.length - 1}]]`; });
  // Format specifiers: %% and %[+ -]digits/spec.
  s = s.replace(/%%|%[+\-]?\d*\.?\d*[sdif]/g, m => { fmt.push(m); return `[[F${fmt.length - 1}]]`; });
  // Newlines and decorative symbols that the machine translator likes to eat.
  s = s.replace(/\r?\n/g, () => { return '[[NL]]'; });
  s = s.replace(decoRe, m => { decos.push(m); return `[[S${decos.length - 1}]]`; });
  // Per-language source hints that disambiguate words the machine translator gets wrong.
  if (lang === 'ja' || lang === 'ko' || lang === 'zh') {
    s = s.replace(/\bthe house (\[\[V\d+\]\])/g, 'the noble house $1');
    s = s.replace(/(^|[^A-Za-z])house (\[\[V\d+\]\])/g, '$1noble house $2');
  }
  // Capital means a capital city everywhere in the game texts, not a capital letter or money.
  s = s.replace(/\bcapitals\b/g, 'capital cities');
  s = s.replace(/\bcapital\b/g, m => m[0] === 'C' ? 'Capital city' : 'capital city');
  // "hold a capital / territory" means control it, not hold a physical object in the hand.
  s = s.replace(/\bhold (\[\[F\d+\]\]|\d+)/g, 'control $1');
  s = s.replace(/\bhold at least\b/g, 'control at least');
  s = s.replace(/\bhold ([A-Z][A-Za-z'-]+)/g, 'control $1');
  s = s.replace(/\b(you|we|they) hold\b/gi, (m, w) => `${w} control`);
  s = s.replace(/\bcapital cities held\b/g, 'capital cities controlled');
  s = s.replace(/\bon top\b/g, 'extra');
  // A sally is a sortie (the word also looks like a woman's name); engines are siege engines.
  s = s.replace(/\bSally\b/g, 'Sortie').replace(/\bsally\b/g, 'sortie');
  s = s.replace(/(?<!siege )\bengines\b/g, 'siege engines');
  return { text: s, lead, tail, fmt, vars, plurs, decos, lang };
}

// Restores the masked pieces. Format specifiers become indexed: %1$d, %2$s (1-based arguments).
function unmask(tr, info, lang) {
  let s = tr;
  const problems = [];
  const restore = (tag, list, fn) => {
    for (let i = 0; i < list.length; i++) {
      const re = new RegExp(`\\[\\[${tag}${i}\\]\\]`, 'g');
      const n = (s.match(re) || []).length;
      if (n !== 1) problems.push(`${tag}${i}:${n}`);
      s = s.replace(re, fn(list[i], i));
    }
  };
  restore('V', info.vars, n => `{${n}}`);
  restore('P', info.plurs, (slot) => {
    const t = PLURALS[lang][slot.replace(/[{}]/g, '')];
    if (!t) { problems.push('plural:' + slot); return slot; }
    return `{${t}}`;
  });
  restore('S', info.decos, ch => ch);
  let arg = 0;
  restore('F', info.fmt, (spec) => {
    if (spec === '%%') return '%%';
    arg += 1;
    return `%${arg}$${spec.slice(1)}`;
  });
  // newlines have no index
  if (s.includes('[[NL]]')) s = s.replace(/\[\[NL\]\]/g, '\n');
  if (/\[\[[A-Z]+\]\]/.test(s)) problems.push('leftover-token');
  // tidy spaces the translator leaves around CJK/placeholders only where clearly accidental
  s = s.replace(/ +([，。！？：；、])/g, '$1');
  s = info.lead + s.trim() + info.tail;
  return { text: s, problems };
}

async function translateBatch(list, tl) {
  const url = 'https://translate.googleapis.com/translate_a/t?client=gtx&sl=en&tl=' + encodeURIComponent(tl);
  const body = new URLSearchParams();
  for (const q of list) body.append('q', q);
  for (let attempt = 0; attempt < 6; attempt++) {
    try {
      const r = await fetch(url, {
        method: 'POST',
        headers: { 'Content-Type': 'application/x-www-form-urlencoded; charset=UTF-8', 'User-Agent': 'Mozilla/5.0' },
        body,
      });
      if (r.status === 429 || r.status >= 500) { await new Promise(res => setTimeout(res, 1200 * (attempt + 1))); continue; }
      if (!r.ok) throw new Error('HTTP ' + r.status);
      const text = await r.text();
      let arr;
      try { arr = JSON.parse(text); } catch (e) { throw new Error('bad json: ' + text.slice(0, 120)); }
      if (!Array.isArray(arr) || arr.length !== list.length) throw new Error('batch length ' + (Array.isArray(arr) ? arr.length : typeof arr) + ' != ' + list.length);
      return arr;
    } catch (e) {
      if (attempt === 5) throw e;
      await new Promise(res => setTimeout(res, 800 * (attempt + 1)));
    }
  }
  throw new Error('translate failed');
}

const CACHE_DIR = path.join(ROOT, 'out', 'locale_cache');
function cachePath(lang, file) { return path.join(CACHE_DIR, lang, file + '.json'); }
function loadCache(lang, file) {
  const p = cachePath(lang, file);
  try { return JSON.parse(fs.readFileSync(p, 'utf8')); } catch (e) { return {}; }
}
function saveCache(lang, file, cache) {
  fs.mkdirSync(path.dirname(cachePath(lang, file)), { recursive: true });
  fs.writeFileSync(cachePath(lang, file), JSON.stringify(cache, null, 1));
}

const OVERRIDES = {};
for (const f of fs.readdirSync(__dirname).filter(n => /^overrides.*\.json$/.test(n)).sort()) {
  Object.assign(OVERRIDES, JSON.parse(fs.readFileSync(path.join(__dirname, f), 'utf8')));
}

async function translateFile(lang, file) {
  const src = JSON.parse(fs.readFileSync(path.join(ROOT, file.src), 'utf8'));
  const cache = opt.force === '1' ? {} : loadCache(lang, file.name);
  const tl = LANGS[lang].tl;
  const keys = Object.keys(src);
  const pending = [];
  const infos = new Map();
  for (const k of keys) {
    const v = src[k];
    if (cache[k] && cache[k].src === v) continue;
    const info = mask(v, lang);
    infos.set(k, info);
    pending.push({ k, v, info, q: info.text });
  }
  // Group into batches by count and characters.
  const batches = [];
  let cur = [], chars = 0;
  for (const p of pending) {
    if (cur.length >= 60 || (cur.length && chars + p.q.length > 3500)) { batches.push(cur); cur = []; chars = 0; }
    cur.push(p); chars += p.q.length;
  }
  if (cur.length) batches.push(cur);
  console.log(`[${lang}/${file.name}] ${keys.length} keys, ${pending.length} to translate, ${batches.length} batches`);
  const failures = [];
  for (const b of batches) {
    let arr;
    try { arr = await translateBatch(b.map(p => p.q), tl); }
    catch (e) {
      // retry one by one
      arr = [];
      for (const p of b) {
        try { arr.push((await translateBatch([p.q], tl))[0]); }
        catch (e2) { arr.push(p.q); failures.push(p.k + ': ' + e2.message); }
      }
    }
    for (let i = 0; i < b.length; i++) {
      const p = b[i];
      let tr = arr[i];
      if (Array.isArray(tr)) tr = tr[0]; // some responses wrap in arrays
      const { text, problems } = unmask(String(tr), p.info, lang);
      if (problems.length) failures.push(`${p.k}: ${problems.join(', ')}`);
      cache[p.k] = { src: p.v, text };
    }
    saveCache(lang, file.name, cache);
  }
  const out = {};
  const nameKey = /^(country|province|city|unit)\.[^.@]+(@[^.]+)?$/;
  const cap = s => { const t = String(s); if (!t) return t; const c = [...t][0]; return c.toUpperCase() + t.slice(c.length); };
  const tidy = (s, k, srcText) => {
    let t = String(s).replace(/\u200b/g, '').replace(/\u2192/g, '›');
    if (nameKey.test(k)) t = cap(t);
    // Machine-translation fixes for word senses that the English source does not disambiguate.
    if (lang === 'zh') {
      t = t.replace(/房子/g, '家族')
        .replace(/两栋家族/g, '两大家族')
        .replace(/很棒的家族/g, '满意的家族')
        .replace(/坚固之家/g, '强势家族')
        .replace(/标尺/g, '统治者')
        .replace(/尺子/g, '统治者')
        .replace(/莎莉/g, '出击')
        .replace(/引擎/g, '攻城器械');
    }
    if (lang === 'pt') t = t.replace(/\bSortie\b/g, 'Sortida');
    if (lang === 'pt' && /\bturns?\b/i.test(srcText || '')) {
      const fixes = [
        [/Fim da curva/g, 'Fim do turno'], [/na última curva/gi, 'no último turno'], [/última curva/gi, 'último turno'],
        [/nesta curva/gi, 'neste turno'], [/Próxima curva/g, 'Próximo turno'], [/próxima curva/g, 'próximo turno'],
        [/as primeiras voltas/gi, 'os primeiros turnos'], [/primeiras voltas/gi, 'primeiros turnos'],
        [/quantas voltas/gi, 'quantos turnos'], [/para uma volta/gi, 'para um turno'],
        [/limite de giro/gi, 'limite de turnos'], [/uma volta/gi, 'um turno'], [/\bgiro\b/gi, 'turno'],
      ];
      for (const [re, to] of fixes) t = t.replace(re, to);
    }
    if (lang === 'de' && /\bturns?\b/i.test(srcText || '')) {
      t = t.replace(/\bWende\b/g, 'Runde').replace(/\bWendungen\b/g, 'Runden');
    }
    if (lang === 'ko' && /\bturns?\b/i.test(srcText || '')) {
      t = t.replace(/회전/g, '턴');
    }
    if (lang === 'ko' && /\bengines?\b/i.test(srcText || '')) {
      t = t.replace(/공성 공성/g, '공성').replace(/공성 엔진/g, '공성 병기').replace(/엔진/g, '공성 병기')
        .replace(/공성 병기이/g, '공성 병기가').replace(/공성 병기을/g, '공성 병기를').replace(/공성 병기에/g, '공성 병기에');
    }
    return t;
  };
  const override = (name, key) => {
    for (const k of [`${name}:${key}`, key]) {
      const o = OVERRIDES[k];
      if (o && typeof o[lang] === 'string') return o[lang];
    }
    return undefined;
  };
  for (const k of keys) {
    const ov = override(file.name, k);
    if (ov !== undefined) out[k] = ov;
    else if (cache[k] && cache[k].src === src[k] && cache[k].text !== '') out[k] = tidy(cache[k].text, k, src[k]);
    else out[k] = src[k];
  }
  // Native language name in Settings.
  if (file.name === 'client') out['cl.lang.name'] = override('client', 'cl.lang.name') || LANGS[lang].name;
  if (failures.length) console.log(`[${lang}/${file.name}] token warnings (${failures.length}):\n  ` + failures.slice(0, 40).join('\n  '));
  return out;
}

function writeLocale(rel, data) {
  const p = path.join(ROOT, rel);
  fs.mkdirSync(path.dirname(p), { recursive: true });
  const txt = JSON.stringify(data, null, 1).replace(/\n/g, '\r\n') + '\r\n';
  fs.writeFileSync(p, txt);
}

async function main() {
  const targets = opt.lang === 'all' ? Object.keys(LANGS) : opt.lang.split(',');
  for (const lang of targets) {
    if (!LANGS[lang]) { console.error('unknown language', lang); process.exit(2); }
    if (opt.force === '1') { try { fs.rmSync(path.join(CACHE_DIR, lang), { recursive: true, force: true }); } catch (e) {} }
    for (const file of FILES) {
      const started = Date.now();
      const data = await translateFile(lang, file);
      writeLocale(file.out(lang), data);
      if (file.copy) writeLocale(file.copy(lang), data);
      console.log(`[${lang}/${file.name}] wrote ${file.out(lang)} in ${((Date.now() - started) / 1000).toFixed(1)}s`);
    }
  }
}

main().catch(e => { console.error(e); process.exit(1); });
