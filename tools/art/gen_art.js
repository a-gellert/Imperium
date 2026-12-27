#!/usr/bin/env node
// Procedural art for the Defold client: UI kit (9-slice panels and buttons), icons, campaign
// maps (territories, coast, relief, roads, rivers) and the battle field. No external art and
// no dependencies. The painted sprite masters live in tools/art/icons. Do not edit generated PNGs.
//
//   node tools/art/gen_art.js --icons-only   (rebuild the icon PNGs and UI atlas)
//   node tools/art/gen_art.js --battle-only  (soldiers, dust, arrows and battle.atlas)
//   node tools/art/gen_art.js --ui-only      (the same with panels, buttons and emblems; battle and maps stay)
//   node tools/art/gen_art.js [--client clients/defold] [--preview out/art_preview.png]
//
// Writes  <client>/assets/{ui,maps,battle}/*.png, <client>/assets/{ui,battle,map_<scenario>}.atlas
// and the map layouts <client>/data/maps/<scenario>.json used by the Lua client for labels,
// tokens and click tests. Scenarios are read from content/scenarios/<name>/<name>.json.
//
// Maps are drawn from real coastlines (COAST) and hand-placed province sites (LAYOUTS). Borders
// without a road get a mountain ridge; a road without a shared border prints a warning.
//   --stats              print province areas and the neighbours that the drawn borders give
//   --neighbors <name>   store those neighbours in the scenario (changes the game: rerun the tests)
'use strict';

const fs = require('fs');
const path = require('path');
const { Worker, isMainThread, workerData } = require('worker_threads');

const ROOT = path.resolve(__dirname, '..', '..');
const args = process.argv.slice(2);
const flag = (name, def) => {
  const i = args.indexOf(name);
  return i >= 0 ? args[i + 1] : def;
};
const CLIENT = path.resolve(ROOT, flag('--client', 'clients/defold'));
const PREVIEW = flag('--preview', path.join('out', 'art_preview.png'));
const ASSETS = path.join(CLIENT, 'assets');

const { clamp, smooth, hex, mix, rng, hash2, vnoise, fbm, Img, S, cov1 } = require('./canvas.js');

const icons = require('./icons');

// ------------------------------------------------------------------ UI kit (9-slice safe)
const UI = {};
UI.white = () => new Img(8, 8).fill(() => [255, 255, 255, 1]);
UI.circle = () => {
  const img = new Img(64, 64);
  return img.paint(cov1(S.circle(32, 32, 30.5)), [255, 255, 255]);
};
UI.ring = () => new Img(64, 64).paint(cov1(S.ring(32, 32, 28, 4)), [255, 255, 255]);
UI.soft = () =>
  new Img(64, 64).fill((x, y) => {
    const d = Math.hypot(x - 32, y - 32) / 32;
    return [255, 255, 255, Math.pow(clamp(1 - d, 0, 1), 1.6)];
  });
UI.shadow = () =>
  new Img(64, 64).fill((x, y) => {
    const d = S.rect(32, 32, 14, 14, 6)(x, y);
    return [0, 0, 0, 0.55 * (1 - smooth(-6, 16, d))];
  });
const BRONZE_LINE = '#b98a4a', BRONZE_DARK = '#5c4022';
// Dark wood with a bronze frame; corners carry small studs.
function woodPanel(top, bottom, alpha) {
  const img = new Img(64, 64);
  img.paint(cov1(S.rect(32, 32, 31, 31, 7)), hex(BRONZE_DARK), 1);
  img.paint(cov1(S.rect(32, 32, 29.6, 29.6, 6)), hex(BRONZE_LINE), 1);
  const body = new Img(64, 64);
  body.paint(cov1(S.rect(32, 32, 28.2, 28.2, 5)), (x, y) => {
    const grain = fbm(x * 0.05, y * 0.6, 5, 3);
    return mix(mix(hex(top), hex(bottom), y / 64), hex('#000000'), grain * 0.22);
  });
  for (let i = 0; i < 64 * 64; i++) {
    const a = body.d[i * 4 + 3];
    if (a <= 0) continue;
    for (let k = 0; k < 3; k++) img.d[i * 4 + k] = body.d[i * 4 + k] * a + img.d[i * 4 + k] * (1 - a);
    img.d[i * 4 + 3] = Math.max(1 - a, alpha * a + (1 - a));
  }
  img.paint(cov1((x, y) => Math.abs(S.rect(32, 32, 24.5, 24.5, 3)(x, y)) - 0.35), hex(BRONZE_LINE), 0.45);
  for (const [x, y] of [[8, 8], [56, 8], [8, 56], [56, 56]]) img.paint(cov1(S.circle(x, y, 2.4)), hex('#e2b56a'), 0.95);
  return img;
}
UI.panel = () => woodPanel('#2e2118', '#1d140e', 0.97);
UI.panel_dark = () => woodPanel('#221810', '#150e09', 0.93);
// Buttons are drawn in their own colours: a bronze rim around wood, burgundy or gold.
function plate(top, bottom, rim) {
  const img = new Img(64, 64);
  img.paint(cov1(S.rect(32, 33.5, 30.5, 29.5, 8)), [0, 0, 0], 0.45);
  img.paint(cov1(S.rect(32, 32, 30, 29, 8)), hex('#1a110a'));
  img.paint(cov1(S.rect(32, 32, 29, 28, 7.4)), (x, y) => mix(hex(rim), hex('#6b4a26'), y / 64));
  img.paint(cov1(S.rect(32, 32, 27, 26, 6.2)), (x, y) => mix(hex(top), hex(bottom), smooth(4, 60, y)));
  img.paint(cov1(S.rect(32, 17, 24, 9, 5)), [255, 255, 255], 0.06);
  return img;
}
UI.btn_normal = () => plate('#4a3422', '#2c1e13', '#c29450');
UI.btn_dark = () => plate('#33241a', '#1c130c', '#9a733c');
UI.btn_primary = () => plate('#8f2a20', '#571410', '#dcae62');
UI.btn_active = () => plate('#e8bd6c', '#b98438', '#fff0c0');
UI.btn_good = () => plate('#4d6a30', '#2c4019', '#c9b060');
UI.btn_disabled = () => plate('#2f261f', '#211a15', '#5f4d38');
// Greek key under the top bar.
UI.meander = () => {
  const w = 1280, h = 12, img = new Img(w, h).fill(() => [30, 20, 12, 1]);
  img.paint((x, y) => (y < 1.2 || y > h - 1.2 ? 1 : 0), hex(BRONZE_LINE), 0.9);
  for (let i = 0; i < w / 16; i++) {
    const x = i * 16;
    for (const [ax, ay, bx, by] of [[x + 1, 9.5, x + 1, 3], [x + 1, 3, x + 12, 3], [x + 12, 3, x + 12, 7.5], [x + 12, 7.5, x + 6, 7.5], [x + 6, 7.5, x + 6, 5.4], [x + 1, 9.5, x + 17, 9.5]]) {
      img.paint(cov1(S.line(ax, ay, bx, by, 1.1)), hex('#d9ad62'), 0.9, Math.min(ax, bx) - 2, 0, Math.max(ax, bx) + 2, h);
    }
  }
  return img;
};
UI.tab = () => {
  const img = new Img(64, 64);
  img.paint(cov1(S.rect(32, 32, 30, 29, 6)), (x, y) => mix([255, 255, 255], [225, 225, 225], y / 64));
  return img;
};
// The standards of the states: see banners.js.
Object.assign(UI, require('./banners.js').pictures());
UI.chevron = () => new Img(32, 16).paint(cov1(S.union(S.line(4, 12, 16, 4.5, 4.4), S.line(16, 4.5, 28, 12, 4.4))), (x, y) => mix(hex('#ffe08a'), hex('#d79a2c'), y / 16));
UI.bar = () => new Img(32, 16).paint(cov1(S.rect(16, 8, 15.5, 7.5, 7.5)), [255, 255, 255]);
UI.bar_frame = () => new Img(32, 32).paint(cov1((x, y) => Math.abs(S.rect(16, 16, 14.5, 7.5, 7.5)(x, y)) - 0.9), [50, 36, 22]);
UI.shield = () => {
  // Army token: heraldic shield, white body (tinted at runtime) with a dark rim and highlight.
  const img = new Img(56, 64);
  const sh = S.poly([[6, 6], [50, 6], [50, 30], [44, 46], [28, 60], [12, 46], [6, 30]]);
  img.paint(cov1((x, y) => sh(x, y) - 2.2), [36, 24, 14]);
  img.paint(cov1(sh), (x, y) => mix([255, 255, 255], [196, 196, 196], y / 64));
  img.paint(cov1(S.inter(sh, S.rect(16, 20, 10, 14))), [255, 255, 255], 0.25);
  return img;
};
// The adviser's frame around what should be pressed: a hollow rounded rectangle with a soft glow.
UI.focus = () => {
  const img = new Img(64, 64);
  const edge = S.rect(32, 32, 24, 24, 9);
  img.paint((x, y) => 0.55 * (1 - smooth(0, 7.5, Math.abs(edge(x, y)))), [255, 255, 255]);
  img.paint(cov1((x, y) => Math.abs(edge(x, y)) - 1.7), [255, 255, 255]);
  return img;
};
// The living map: a camp and a tower before a besieged city, smoke, fire, ships and the shadow of clouds.
UI.map_camp = () => {
  const img = new Img(84, 44), ink = hex('#2a1a0e');
  const tent = (x, y, k) => {
    const box = [x - 16 * k, y - 22 * k, x + 16 * k, y + 3];
    img.paint(cov1((px, py) => S.poly([[x - 13 * k, y], [x, y - 16 * k], [x + 13 * k, y]])(px, py) - 1.1), ink, 1, ...box);
    img.paint(cov1(S.poly([[x - 13 * k, y], [x, y - 16 * k], [x + 13 * k, y]])), (px) => (px < x ? hex('#f0e0bc') : hex('#b99a6c')), 1, ...box);
    img.paint(cov1(S.poly([[x - 3 * k, y], [x, y - 9 * k], [x + 3 * k, y]])), hex('#4a2f1c'), 1, ...box);
    img.paint(cov1(S.line(x, y - 16 * k, x, y - 22 * k, 1.1)), ink, 1, ...box);
    img.paint(cov1(S.poly([[x, y - 22 * k], [x + 7 * k, y - 20 * k], [x, y - 17.4 * k]])), hex('#b3271d'), 1, ...box);
  };
  tent(24, 27, 0.8); tent(60, 27, 0.8); tent(42, 34, 1);
  for (let x = 3; x < 83; x += 5.4) {
    const y = 36 + Math.sin((x / 84) * Math.PI) * 5;
    img.paint(cov1(S.line(x, y + 2, x, y - 7, 2.6)), ink, 1);
    img.paint(cov1(S.line(x, y + 1.4, x, y - 6.4, 1.4)), hex('#a5794a'), 1);
  }
  return img;
};
UI.map_tower = () => {
  const img = new Img(30, 46), ink = hex('#2a1a0e');
  const body = S.poly([[7, 39], [9.5, 8], [20.5, 8], [23, 39]]);
  img.paint(cov1((x, y) => body(x, y) - 1.2), ink);
  img.paint(cov1(body), (x, y) => mix(hex('#c39458'), hex('#74502c'), clamp((x - 7) / 16, 0, 1) * 0.8 + ((y % 6) < 1.2 ? 0.4 : 0)));
  for (const y of [15, 24]) img.paint(cov1(S.rect(15, y, 2.4, 2.6)), ink);
  for (const x of [10, 15, 20]) img.paint(cov1(S.rect(x, 6, 1.7, 2.4)), ink);
  img.paint(cov1(S.poly([[21, 12], [29, 9], [29, 11.4], [21, 16]])), hex('#8a6238'));
  for (const x of [9, 21]) { img.paint(cov1(S.circle(x, 40, 4.4)), ink); img.paint(cov1(S.circle(x, 40, 2)), hex('#a5794a')); }
  return img;
};
UI.map_fire = () => {
  const img = new Img(18, 26);
  img.paint(cov1(S.poly([[3, 23], [1.6, 15], [5, 10], [6, 4], [9.6, 1], [10, 8], [13, 7], [16.4, 15], [14.6, 23], [9, 25]])), (x, y) => mix(hex('#ffb347'), hex('#c8321a'), y / 26));
  img.paint(cov1(S.poly([[5.6, 23], [6, 16], [9, 11], [12, 16], [12, 23], [9, 24.6]])), hex('#ffe9a0'));
  return img;
};
UI.puff = () => new Img(48, 48).fill((x, y) => {
  const d = Math.hypot(x - 24, y - 24) / 23;
  return [255, 255, 255, Math.pow(clamp(1 - d, 0, 1), 0.9) * clamp(fbm(x * 0.11, y * 0.11, 29, 4) * 1.9 - 0.4, 0, 1)];
});
UI.cloud = () => new Img(256, 144).fill((x, y) => {
  const d = Math.hypot((x - 128) / 122, (y - 72) / 66);
  return [255, 255, 255, smooth(0.42, 0.72, fbm(x * 0.022, y * 0.034, 57, 4) + 0.34 - d * 0.5) * clamp((1 - d) * 3, 0, 1)];
});
UI.boat = () => {
  const img = new Img(44, 40), ink = hex('#1c120a');
  for (const [y, a] of [[33, 0.55], [36, 0.3]]) img.paint(cov1(S.line(4, y, 40, y, 1.3)), hex('#cfe6e6'), a);
  const hull = S.poly([[5, 24], [3, 17], [8, 23], [34, 23], [40, 16], [39, 25], [33, 32], [11, 32]]);
  img.paint(cov1((x, y) => hull(x, y) - 0.9), ink);
  img.paint(cov1(hull), (x, y) => mix(hex('#a8743c'), hex('#5d3a1c'), clamp((y - 22) / 10, 0, 1)));
  img.paint(cov1(S.line(21, 24, 21, 3, 1.7)), ink);
  const sail = S.poly([[11, 6], [32, 6], [34, 12], [31.6, 19], [11.6, 19], [13.4, 12]]);
  img.paint(cov1((x, y) => sail(x, y) - 0.9), ink);
  img.paint(cov1(sail), (x, y) => ((x > 18.4 && x < 24.6) ? hex('#b3271d') : mix(hex('#f7ead0'), hex('#d3ba8c'), y / 24)));
  for (let x = 12; x < 34; x += 5) img.paint(cov1(S.line(x, 27, x - 3, 34, 1)), ink, 0.8);
  return img;
};
UI.arrow = () => new Img(32, 32).paint(cov1(S.poly([[4, 4], [30, 16], [4, 28], [10, 16]])), [255, 255, 255]);
UI.dash = () => new Img(16, 8).paint(cov1(S.rect(8, 4, 6, 2.2, 2.2)), [255, 255, 255]);
UI.star = () => {
  const pts = [];
  for (let i = 0; i < 10; i++) {
    const r = i % 2 === 0 ? 30 : 13;
    const a = -Math.PI / 2 + (i * Math.PI) / 5;
    pts.push([32 + Math.cos(a) * r, 33 + Math.sin(a) * r]);
  }
  const img = new Img(64, 64);
  img.paint(cov1((x, y) => S.poly(pts)(x, y) - 2.5), [60, 36, 12]);
  img.paint(cov1(S.poly(pts)), (x, y) => mix(hex('#ffe08a'), hex('#d89a2a'), y / 64));
  return img;
};
const WHITE_INK = [255, 255, 255];
const mark = (size, ...shapes) => {
  const img = new Img(size, size);
  for (const sh of shapes) img.paint(cov1(sh), WHITE_INK);
  return img;
};
const mirror = (fn) => (x, y) => fn(64 - x, y);
// A walking beast: body, neck and head, four legs, tail; the details make the species.
function beast({ body = 9, hump = 0, head = 7, headY = 24, legs = 15, snout = 6, extra = [] }) {
  return S.union(
    S.ellipse(30, 32, 19, body), S.ellipse(38, 30 - hump, 12, body + hump * 0.6),
    S.poly([[40, 24 - hump], [52, headY - 4], [54, headY + 7], [44, 36]]),
    S.circle(52, headY, head), S.poly([[54, headY - 4], [54 + snout, headY], [54 + snout - 1, headY + 5], [52, headY + 6]]),
    S.poly([[14, 34], [20, 34], [19, 38 + legs], [15, 38 + legs]]), S.poly([[22, 36], [27, 36], [28, 37 + legs], [24, 37 + legs]]),
    S.poly([[36, 36], [41, 36], [39, 37 + legs], [35, 37 + legs]]), S.poly([[43, 34], [48, 33], [50, 38 + legs], [46, 38 + legs]]),
    ...extra);
}
const EMBLEM = {
  // Rome: an eagle with spread wings
  rome: () => {
    const wing = S.union(S.poly([[30, 26], [8, 10], [3, 18], [10, 22], [5, 27], [13, 29], [9, 35], [17, 35], [15, 41], [23, 38], [30, 42]]), S.line(8, 11, 28, 27, 4));
    return S.union(wing, mirror(wing), S.ellipse(32, 34, 7.5, 14), S.circle(32, 16, 5.5), S.poly([[34, 13], [42, 17], [35, 20]]), S.poly([[26, 44], [38, 44], [42, 58], [32, 53], [22, 58]]), S.line(27, 46, 22, 52, 3), S.line(37, 46, 42, 52, 3));
  },
  // Etruria: a lion with a mane
  etruria: () => beast({ head: 7, headY: 22, legs: 16, snout: 5, extra: [S.circle(47, 24, 11.5), S.arc(10, 24, 9, 3.4, -0.4 * Math.PI, 0.45 * Math.PI), S.circle(12, 14, 4), S.circle(50, 12.5, 3.2)] }),
  // Samnium: a charging bull
  samnium: () => beast({ body: 11, hump: 4, head: 7.5, headY: 29, legs: 14, snout: 6, extra: [S.arc(52, 14, 8, 3.6, 0.12 * Math.PI, 0.9 * Math.PI), S.arc(8, 34, 8, 2.6, -0.5 * Math.PI, 0.35 * Math.PI)] }),
  // Lucania: a wolf
  lucania: () => beast({ body: 7.5, head: 6, headY: 22, legs: 17, snout: 9, extra: [S.poly([[47, 19], [48, 8], [53, 17]]), S.poly([[52, 17], [56, 8], [57, 19]]), S.poly([[14, 28], [2, 40], [4, 48], [12, 40], [18, 34]])] }),
  // Tarentum: a dolphin
  tarentum: () => S.union(S.sub(S.circle(30, 40, 25), S.circle(33, 50, 24)), S.ellipse(50, 32, 9, 7), S.poly([[55, 32], [63, 38], [54, 38]]), S.poly([[26, 18], [34, 6], [38, 20]]), S.poly([[4, 40], [0, 56], [10, 50], [18, 58], [14, 40]]), S.poly([[40, 34], [44, 46], [34, 38]])),
  // Senones: a boar with raised bristles
  senones: () => beast({ body: 11, hump: 5, head: 8, headY: 30, legs: 11, snout: 9, extra: [...[0, 1, 2, 3, 4, 5, 6].map((i) => S.poly([[18 + i * 5, 21 - i * 0.6], [20 + i * 5, 8 - (i > 2 ? 1 : 0)], [23 + i * 5, 20 - i * 0.6]])), S.poly([[56, 32], [62, 23], [60, 34]])] }),
  // Athens: an owl
  athens: () => S.union(
    S.sub(S.union(S.ellipse(32, 39, 16, 19), S.ellipse(32, 19, 17, 13), S.poly([[15, 16], [14, 2], [28, 9]]), S.poly([[49, 16], [50, 2], [36, 9]])),
      S.union(S.circle(24, 19, 6.4), S.circle(40, 19, 6.4), S.poly([[29, 24], [35, 24], [32, 32]]), S.line(25, 40, 25, 50, 2), S.line(32, 38, 32, 52, 2), S.line(39, 40, 39, 50, 2))),
    S.circle(24, 19, 2.8), S.circle(40, 19, 2.8), S.line(26, 56, 24, 62, 3), S.line(38, 56, 40, 62, 3)),
  // Sparta: the lambda of the shields
  sparta: () => S.union(S.poly([[27, 4], [37, 4], [60, 58], [47, 58], [32, 21], [17, 58], [4, 58]])),
  // Thebes: a Boeotian shield with the club of Heracles
  thebes: () => S.sub(S.ellipse(32, 32, 25, 29), S.union(S.circle(3, 32, 10), S.circle(61, 32, 10), S.poly([[29, 54], [35, 54], [39, 18], [36, 10], [28, 10], [25, 18]]))),
  // Argos: a wolf's head
  argos: () => S.sub(S.poly([[6, 60], [9, 38], [16, 24], [15, 4], [27, 15], [34, 6], [38, 20], [60, 33], [58, 40], [42, 42], [50, 50], [36, 49], [34, 60]]), S.union(S.circle(36, 27, 2.6), S.line(16, 44, 24, 56, 2))),
  // Thessaly: a horse at a gallop
  thessaly: () => beast({ body: 8, head: 5.5, headY: 15, legs: 17, snout: 10, extra: [S.poly([[36, 26], [46, 9], [56, 16], [48, 36]]), S.poly([[47, 11], [48, 3], [53, 10]]), S.poly([[14, 28], [3, 34], [2, 50], [8, 42], [17, 36]])] }),
  // Macedon: a star of sixteen rays
  macedon: () => S.union(S.circle(32, 32, 9), ...Array.from({ length: 16 }, (_, i) => {
    const a = (i * Math.PI) / 8, r = i % 2 ? 22 : 30, c = Math.cos(a), s = Math.sin(a);
    return S.poly([[32 + c * r, 32 + s * r], [32 + c * 9 - s * 3, 32 + s * 9 + c * 3], [32 + c * 9 + s * 3, 32 + s * 9 - c * 3]]);
  })),
  // Epirus: the thunderbolt of Zeus of Dodona
  epirus: () => {
    const half = S.union(S.poly([[32, 1], [37, 22], [32, 30], [27, 22]]), S.arc(20, 22, 11, 4, -0.5 * Math.PI, 0.35 * Math.PI), S.arc(44, 22, 11, 4, 0.65 * Math.PI, 1.5 * Math.PI), S.poly([[22, 5], [22, 17], [13, 9]]), S.poly([[42, 5], [42, 17], [51, 9]]));
    return S.union(half, (x, y) => half(x, 64 - y), S.ellipse(32, 32, 9, 6));
  },
  // Carthage: the sign of Tanit
  carthage: () => S.union(S.sub(S.poly([[32, 26], [55, 60], [9, 60]]), S.poly([[32, 37], [44, 55], [20, 55]])), S.line(8, 27, 56, 27, 5), S.line(9, 27, 7, 18, 4), S.line(55, 27, 57, 18, 4), S.circle(32, 13, 9)),
  // Numidia: the head of a horse
  numidia: () => S.sub(horse, S.circle(40, 24, 2.4)),
  // Celtiberians: the head of a bull
  celtiberia: () => { const h = S.union(S.arc(18, 12, 13, 5, 0.02 * Math.PI, 0.72 * Math.PI), S.poly([[18, 27], [5, 32], [17, 36]])); return S.sub(S.union(h, mirror(h), S.poly([[17, 22], [47, 22], [43, 46], [38, 60], [26, 60], [21, 46]])), S.union(S.circle(25, 35, 2.6), S.circle(39, 35, 2.6), S.line(28, 55, 36, 55, 2))); },
  // Arverni: the wheel of Taranis
  arverni: () => S.union(S.ring(32, 32, 26, 5), S.circle(32, 32, 7), ...[0, 1, 2, 3].map((i) => { const a = (i * Math.PI) / 4, c = Math.cos(a) * 26, s = Math.sin(a) * 26; return S.line(32 - c, 32 - s, 32 + c, 32 + s, 3.4); })),
  // Britons: a triskele
  britons: () => S.union(S.circle(32, 32, 5), ...[0, 1, 2].map((i) => { const a = (i * 2 * Math.PI) / 3 - Math.PI / 2, x = 32 + Math.cos(a) * 15, y = 32 + Math.sin(a) * 15; return S.union(S.arc(x, y, 12, 5, a - 0.85 * Math.PI, a + 0.75 * Math.PI), S.circle(x, y, 4)); })),
  // Suebi: the holy tree
  suebi: () => S.union(S.rect(32, 46, 3.6, 16), S.poly([[32, 2], [46, 20], [18, 20]]), S.poly([[32, 12], [52, 34], [12, 34]]), S.poly([[32, 24], [58, 48], [6, 48]])),
  // Dacians: two falxes
  dacia: () => { const h = S.union(S.arc(27, 30, 23, 5.4, -0.62 * Math.PI, 0.04 * Math.PI), S.line(49, 31, 36, 60, 4.6), S.poly([[18, 12], [22, 3], [25, 10]])); return S.union(h, mirror(h)); },
  // Scythia: a stag with branching antlers
  scythia: () => beast({ body: 7.5, head: 5, headY: 24, legs: 17, snout: 7, extra: [S.line(48, 21, 42, 4, 3), S.line(45, 13, 33, 8, 2.6), S.line(47, 17, 34, 17, 2.6), S.line(51, 21, 59, 5, 3), S.line(56, 11, 62, 14, 2.4)] }),
  // Achaean League: its monogram
  achaea: () => S.union(S.line(32, 5, 10, 59, 6), S.line(32, 5, 54, 59, 6), S.line(12, 24, 52, 50, 4.6), S.line(52, 24, 12, 50, 4.6)),
  // Pontus: a crescent and a star
  pontus: () => S.union(S.sub(S.circle(30, 34, 27), S.circle(36, 25, 23)), ...Array.from({ length: 8 }, (_, i) => { const a = (i * Math.PI) / 4, c = Math.cos(a), s = Math.sin(a); return S.poly([[40 + c * 14, 20 + s * 14], [40 - s * 3.4, 20 + c * 3.4], [40 + s * 3.4, 20 - c * 3.4]]); })),
  // Egypt: the ankh
  egypt: () => S.union(S.sub(S.ellipse(32, 18, 13, 16), S.ellipse(32, 18, 6.5, 10)), S.poly([[29, 31], [35, 31], [38, 62], [26, 62]]), S.poly([[32, 34], [54, 30], [54, 43], [32, 39]]), S.poly([[32, 34], [10, 30], [10, 43], [32, 39]])),
  // Seleucids: the anchor of Seleucus
  seleucids: () => S.union(S.ring(32, 9, 6, 3.6), S.line(32, 14, 32, 56, 5.4), S.line(19, 21, 45, 21, 5), S.arc(32, 34, 23, 5.4, 0.08 * Math.PI, 0.92 * Math.PI), S.poly([[3, 44], [8, 29], [18, 41]]), S.poly([[61, 44], [56, 29], [46, 41]])),
  // Armenia: the wheel of eternity
  armenia: () => S.union(S.circle(32, 32, 4), ...Array.from({ length: 6 }, (_, i) => { const a = (i * Math.PI) / 3; return S.arc(32 + Math.cos(a) * 14, 32 + Math.sin(a) * 14, 13.5, 6, a - 0.95 * Math.PI, a + 0.02 * Math.PI); })),
  // Media: a fire altar
  media: () => S.union(S.rect(32, 58, 21, 4), S.rect(32, 46, 9, 10), S.rect(32, 34, 17, 4), S.sub(S.poly([[32, 1], [41, 13], [45, 22], [41, 31], [23, 31], [19, 22], [25, 15]]), S.poly([[32, 17], [37, 25], [32, 30], [27, 25]]))),
  // Parthia: a drawn bow
  parthia: () => S.union(S.arc(16, 32, 27, 5.6, -0.42 * Math.PI, 0.42 * Math.PI), S.line(23, 7, 12, 32, 2.2), S.line(23, 57, 12, 32, 2.2), spear(4, 32, 63, 32)),
  // Nabataeans: a palm over a well
  nabataea: () => { const leaf = S.union(S.arc(18, 29, 16, 5, -0.72 * Math.PI, -0.03 * Math.PI), S.arc(20, 18, 13, 4.6, -0.75 * Math.PI, 0.05 * Math.PI)); return S.union(leaf, mirror(leaf), S.poly([[30, 16], [34, 16], [37, 54], [27, 54]]), S.ellipse(32, 57, 21, 5)); },
  // signs shared by small states: a ship, the sun, a mountain, crossed axes, a trident, silphium, a camel, an elephant
  ship: () => S.union(S.poly([[4, 42], [12, 45], [50, 45], [58, 30], [62, 32], [54, 58], [12, 58]]), S.rect(30, 26, 1.8, 20), S.poly([[13, 10], [47, 10], [50, 34], [10, 34]]), S.line(12, 60, 6, 64, 3)),
  sun: () => S.union(S.circle(32, 32, 13), ...Array.from({ length: 12 }, (_, i) => { const a = (i * Math.PI) / 6, c = Math.cos(a), s = Math.sin(a); return S.poly([[32 + c * 30, 32 + s * 30], [32 + c * 16 - s * 4, 32 + s * 16 + c * 4], [32 + c * 16 + s * 4, 32 + s * 16 - c * 4]]); })),
  mountain: () => S.sub(S.union(S.poly([[2, 58], [24, 12], [40, 44], [44, 58]]), S.poly([[26, 58], [46, 26], [62, 58]])), S.union(S.poly([[24, 20], [30, 33], [25, 30], [21, 34], [18, 32]]), S.poly([[46, 33], [50, 42], [46, 40], [42, 42]]))),
  axes: () => { const a = S.union(S.line(14, 60, 46, 8, 4.4), S.poly([[36, 4], [58, 14], [50, 34], [40, 22]])); return S.union(a, mirror(a)); },
  trident: () => S.union(S.line(32, 62, 32, 6, 4.6), S.arc(32, 14, 17, 4.6, 0.02 * Math.PI, 0.98 * Math.PI), S.line(15, 15, 15, 6, 4.4), S.line(49, 15, 49, 6, 4.4), S.poly([[32, 0], [38, 11], [26, 11]]), S.poly([[15, 1], [20, 11], [10, 11]]), S.poly([[49, 1], [54, 11], [44, 11]]), S.line(24, 44, 40, 44, 3.6)),
  silphium: () => { const h = S.union(S.arc(20, 40, 12, 4.6, -0.5 * Math.PI, 0.2 * Math.PI), S.arc(19, 24, 12, 4.4, -0.5 * Math.PI, 0.2 * Math.PI), S.circle(20, 27, 4), S.circle(19, 11, 4)); return S.union(h, mirror(h), S.line(32, 62, 32, 14, 5), S.circle(32, 9, 7.5), S.ellipse(32, 60, 12, 3.4)); },
  camel: () => S.poly([[8, 60], [10, 36], [20, 20], [30, 34], [40, 22], [46, 34], [50, 14], [62, 12], [60, 20], [55, 22], [52, 44], [46, 60], [41, 60], [41, 46], [18, 46], [14, 60]]),
  elephant: () => TROOPS.war_elephants(),
  // the small states
  massalia: () => { const leaf = (x, y, a) => { const c = Math.cos(a), s = Math.sin(a); return S.poly([[x, y], [x + c * 9 - s * 5, y + s * 9 + c * 5], [x + c * 19, y + s * 19], [x + c * 9 + s * 5, y + s * 9 - c * 5]]); };
    return S.union(S.line(14, 60, 46, 6, 3.6), ...[0, 1, 2, 3].flatMap((i) => [leaf(20 + i * 7, 50 - i * 12, -0.1), leaf(20 + i * 7, 50 - i * 12, -2.05)]), S.circle(40, 41, 4), S.circle(19, 30, 4)); },
  veneti: () => S.union(S.ring(32, 14, 10, 5), S.line(32, 24, 32, 60, 5.4), S.line(32, 40, 45, 40, 4.6), S.line(32, 50, 45, 50, 4.6), S.line(32, 58, 45, 58, 4.6), S.line(44, 40, 44, 45, 4)),
  insubres: () => S.union(S.poly([[14, 46], [16, 30], [23, 20], [32, 17], [41, 20], [48, 30], [50, 46]]), S.rect(32, 50, 21, 3.4), S.arc(14, 12, 16, 5, 0.02 * Math.PI, 0.62 * Math.PI), S.arc(50, 12, 16, 5, 0.38 * Math.PI, 0.98 * Math.PI), S.circle(32, 13, 4), S.poly([[15, 53], [23, 53], [21, 62]]), S.poly([[49, 53], [41, 53], [43, 62]])),
  aedui: () => S.union(S.line(20, 62, 28, 18, 4.4), S.arc(38, 19, 10, 5, 0.95 * Math.PI, 1.75 * Math.PI), S.poly([[42, 8], [60, 4], [55, 13], [61, 20], [44, 19]]), S.poly([[33, 8], [36, 0], [41, 8]]), S.line(16, 58, 26, 60, 4)),
  helvetii: () => S.union(S.poly([[32, 1], [38, 11], [36.5, 42], [27.5, 42], [26, 11]]), S.line(18, 44, 46, 44, 5), S.line(32, 44, 32, 57, 5), S.circle(32, 59, 4.6)),
  belgae: () => S.union(S.arc(32, 30, 22, 6.4, 0.68 * Math.PI, 2.32 * Math.PI), S.circle(19, 51, 6.6), S.circle(45, 51, 6.6)),
  vascones: () => S.union(...[0, 1, 2, 3].map((i) => { const a = i * Math.PI / 2, c = Math.cos(a), s = Math.sin(a); return S.sub(S.union(S.circle(32 + c * 15 - s * 2, 32 + s * 15 + c * 2, 13.4)), S.circle(32 + c * 14 + s * 13, 32 + s * 14 - c * 13, 10)); }), S.circle(32, 32, 7)),
  lusitani: () => S.union(S.sub(S.circle(32, 32, 24), S.ring(32, 32, 16, 4)), S.sub(S.line(4, 60, 60, 4, 4), S.circle(32, 32, 25)), S.sub(S.line(4, 4, 60, 60, 4), S.circle(32, 32, 25))),
  boii: () => S.union(S.poly([[6, 34], [18, 24], [32, 20], [44, 10], [52, 10], [62, 17], [52, 20], [50, 32], [40, 42], [24, 44], [4, 58], [12, 42]]), S.poly([[20, 26], [30, 4], [42, 26]]), S.line(32, 42, 28, 58, 3), S.line(39, 41, 39, 58, 3), S.line(23, 59, 32, 59, 3), S.line(34, 59, 44, 59, 3)),
  norici: () => S.union(S.poly([[2, 20], [18, 16], [58, 16], [58, 30], [44, 33], [40, 44], [50, 56], [14, 56], [24, 44], [20, 33], [10, 28]]), S.line(30, 10, 54, 3, 4)),
  hiberni: () => S.union(S.line(14, 58, 14, 12, 5.4), S.arc(28, 14, 14, 5.4, 1.0 * Math.PI, 1.75 * Math.PI), S.arc(48, 16, 11, 5, 0.35 * Math.PI, 1.1 * Math.PI), S.line(53, 24, 16, 58, 5.4), S.line(22, 12, 22, 48, 1.9), S.line(29, 16, 29, 42, 1.9), S.line(36, 22, 36, 36, 1.9)),
  caledonii: () => S.union(S.arc(20, 22, 14, 5, -0.9 * Math.PI, 0.55 * Math.PI), S.arc(20, 22, 6, 4.4, -0.2 * Math.PI, 1.1 * Math.PI), S.arc(44, 42, 14, 5, 0.1 * Math.PI, 1.55 * Math.PI), S.arc(44, 42, 6, 4.4, 0.8 * Math.PI, 2.1 * Math.PI), S.line(28, 34, 36, 30, 5)),
  venedae: () => S.union(...[-2, -1, 0, 1, 2].map((i) => S.union(S.line(32, 42, 32 + i * 11, 10 + Math.abs(i) * 4, 3), S.ellipse(32 + i * 11.5, 11 + Math.abs(i) * 4, 4.4, 8.6))), S.line(22, 42, 42, 42, 5), S.poly([[27, 44], [37, 44], [46, 62], [18, 62]])),
  bastarnae: () => S.union(S.ellipse(32, 34, 13, 21), S.sub(S.union(spear(8, 60, 56, 4), spear(56, 60, 8, 4)), S.ellipse(32, 34, 16, 24))),
  scordisci: () => S.union(S.poly([[24, 24], [40, 24], [36, 46], [32, 63], [28, 46]]), S.line(16, 22, 48, 22, 5.4), S.line(32, 22, 32, 9, 6), S.line(23, 6, 41, 6, 6)),
  ardiaei: () => S.union(S.arc(30, 48, 13, 6, -0.5 * Math.PI, 0.9 * Math.PI), S.arc(30, 24, 11.5, 6, 0.5 * Math.PI, 1.62 * Math.PI), S.poly([[32, 7], [46, 6], [56, 13], [46, 19], [33, 17]]), S.line(55, 13, 62, 9, 2), S.line(55, 13, 62, 17, 2), S.line(17, 52, 8, 60, 4)),
  odrysians: () => { const half = S.poly([[30, 16], [18, 6], [6, 6], [2, 22], [6, 38], [18, 38], [30, 28]]); return S.union(half, mirror(half), S.line(32, 3, 32, 62, 5)); },
  byzantium: () => S.sub(S.circle(32, 34, 27), S.circle(32, 21, 23)),
  aetolia: () => S.union(S.sub(S.poly([[32, 1], [47, 27], [38, 44], [26, 44], [17, 27]]), S.line(32, 14, 32, 40, 2.4)), S.poly([[27, 46], [37, 46], [38, 62], [26, 62]])),
  olbia: () => S.union(S.sub(S.union(S.ellipse(28, 32, 23, 13), S.poly([[46, 32], [62, 16], [58, 32], [62, 48]])), S.union(S.circle(15, 29, 3), S.arc(18, 32, 10, 2.4, -0.35 * Math.PI, 0.35 * Math.PI))), S.poly([[22, 21], [34, 9], [38, 22]]), S.poly([[26, 43], [32, 54], [37, 42]])),
  sarmatians: () => S.union(S.ring(32, 40, 13, 5), S.line(32, 27, 32, 8, 5), S.arc(20, 8, 12, 5, 0, 0.9 * Math.PI), S.arc(44, 8, 12, 5, 0.1 * Math.PI, Math.PI), S.line(23, 50, 14, 62, 5), S.line(41, 50, 50, 62, 5)),
  pergamon: () => S.union(S.line(32, 62, 32, 6, 4.6), S.circle(32, 5, 4.6), S.arc(32, 50, 11, 4.4, -0.5 * Math.PI, 0.5 * Math.PI), S.arc(32, 31, 10, 4.4, 0.5 * Math.PI, 1.5 * Math.PI), S.arc(32, 14, 9, 4.4, -0.35 * Math.PI, 0.5 * Math.PI), S.poly([[36, 3], [48, 1], [47, 10], [38, 10]])),
  bithynia: () => S.sub(S.union(S.poly([[14, 60], [17, 22], [47, 22], [50, 60]]), S.rect(32, 19, 19, 4), S.rect(16, 10, 4, 6), S.rect(32, 10, 4, 6), S.rect(48, 10, 4, 6)), S.union(S.rect(32, 54, 6, 8), S.circle(32, 46, 6), S.rect(32, 31, 2, 4))),
  galatia: () => S.sub(S.ellipse(32, 32, 18, 30), S.union(S.sub(S.line(32, 6, 32, 58, 3), S.ellipse(32, 32, 9, 12)), S.ring(32, 32, 9, 2.6))),
  cappadocia: () => S.union(S.poly([[2, 60], [20, 34], [26, 40], [34, 26], [44, 42], [48, 38], [62, 60]]), ...Array.from({ length: 6 }, (_, i) => { const a = (i * Math.PI) / 3 - Math.PI / 2, c = Math.cos(a), s = Math.sin(a); return S.poly([[34 + c * 13, 13 + s * 13], [34 - s * 3.6, 13 + c * 3.6], [34 + s * 3.6, 13 - c * 3.6]]); })),
  colchis: () => { const horn = S.union(S.arc(16, 26, 12, 6, -0.35 * Math.PI, 1.25 * Math.PI), S.arc(17, 27, 4, 4, 0, Math.PI)); return S.union(horn, mirror(horn), S.sub(S.poly([[22, 14], [42, 14], [44, 34], [38, 58], [26, 58], [20, 34]]), S.union(S.circle(26, 32, 2.4), S.circle(38, 32, 2.4)))); },
  iberia: () => S.union(...[[18, 26], [32, 26], [46, 26], [25, 37], [39, 37], [32, 48], [32, 60]].map(([x, y]) => S.circle(x, y, 6.6)), S.line(32, 20, 32, 4, 3.4), S.poly([[32, 14], [38, 3], [54, 3], [58, 14], [46, 18]])),
  albania: () => { const horn = S.arc(8, 34, 25, 6, -0.42 * Math.PI, 0.02 * Math.PI); return S.union(horn, mirror(horn), S.poly([[24, 30], [40, 30], [41, 42], [35, 58], [29, 58], [23, 42]]), S.poly([[24, 34], [10, 38], [22, 42]]), S.poly([[40, 34], [54, 38], [42, 42]])); },
  atropatene: () => { const w = S.union(S.poly([[26, 22], [2, 20], [6, 27], [26, 29]]), S.poly([[26, 30], [8, 30], [13, 36], [26, 36]]), S.poly([[26, 37], [15, 39], [20, 44], [27, 43]])); return S.union(w, mirror(w), S.ring(32, 28, 10, 5), S.poly([[27, 40], [37, 40], [42, 56], [22, 56]])); },
  bactria: () => S.union(S.poly([[26, 6], [38, 6], [43, 16], [36, 52], [28, 52], [21, 16]]), S.circle(32, 8, 8), S.circle(20, 16, 4), S.circle(44, 16, 4), S.circle(23, 29, 3.6), S.circle(41, 29, 3.6), S.line(32, 50, 32, 60, 6), S.line(26, 61, 38, 61, 4)),
  dahae: () => S.union(spear(32, 62, 32, 2), spear(22, 60, 8, 10), spear(42, 60, 56, 10), S.line(20, 48, 44, 48, 4.6)),
  lihyan: () => S.union(S.poly([[14, 30], [50, 30], [44, 42], [20, 42]]), S.poly([[14, 30], [12, 18], [22, 30]]), S.poly([[50, 30], [52, 18], [42, 30]]), S.poly([[27, 42], [37, 42], [42, 62], [22, 62]]), S.arc(28, 14, 6, 3.4, 0.5 * Math.PI, 1.5 * Math.PI), S.arc(34, 6, 5, 3.2, -0.5 * Math.PI, 0.5 * Math.PI), S.line(28, 20, 34, 24, 3)),
  qedar: () => S.sub(S.union(S.poly([[2, 56], [14, 30], [30, 14], [34, 14], [50, 30], [62, 56]]), S.line(27, 6, 34, 16, 3), S.line(37, 6, 30, 16, 3)), S.union(S.poly([[24, 57], [32, 30], [40, 57]]), S.line(14, 40, 20, 57, 2), S.line(50, 40, 44, 57, 2))),
  // states that a revolt brings to life: linked rings, a crown, a helmet over a sword
  rebels_league: () => S.union(S.sub(S.ring(22, 32, 15, 6), S.circle(38, 21, 5)), S.sub(S.ring(42, 32, 15, 6), S.circle(26, 43, 5)), S.line(32, 2, 32, 10, 4), S.line(32, 54, 32, 62, 4)),
  rebels_crown: () => S.union(S.poly([[6, 50], [4, 16], [19, 33], [32, 8], [45, 33], [60, 16], [58, 50]]), S.rect(32, 56, 26, 3.6), S.circle(4, 14, 4), S.circle(32, 7, 4.6), S.circle(60, 14, 4)),
  rebels_generals: () => S.union(S.sub(S.poly([[14, 42], [15, 26], [23, 15], [32, 12], [41, 15], [49, 26], [50, 42], [41, 60], [36, 60], [36, 38], [28, 38], [28, 60], [23, 60]]), S.union(S.ellipse(23, 34, 4, 2.6), S.ellipse(41, 34, 4, 2.6))), S.arc(32, 24, 21, 7, -0.86 * Math.PI, -0.14 * Math.PI)),
  // anybody else
  other: () => S.union(S.ring(32, 32, 20, 5), S.circle(32, 32, 7)),
};
for (const [key, shape] of Object.entries(EMBLEM)) UI['emblem_' + key] = () => mark(64, shape());

const spear = (x0, y0, x1, y1) => {
  const L = Math.hypot(x1 - x0, y1 - y0), ux = (x1 - x0) / L, uy = (y1 - y0) / L;
  return S.union(S.line(x0, y0, x1 - ux * 8, y1 - uy * 8, 3.2), S.poly([[x1, y1], [x1 - ux * 15 - uy * 5, y1 - uy * 15 + ux * 5], [x1 - ux * 15 + uy * 5, y1 - uy * 15 - ux * 5]]));
};
const sword = (x0, y0, x1, y1) => {
  const L = Math.hypot(x1 - x0, y1 - y0), ux = (x1 - x0) / L, uy = (y1 - y0) / L;
  const gx = x0 + ux * 14, gy = y0 + uy * 14;
  return S.union(S.line(gx, gy, x1 - ux * 4, y1 - uy * 4, 6.4), S.poly([[x1, y1], [x1 - ux * 9 - uy * 3.2, y1 - uy * 9 + ux * 3.2], [x1 - ux * 9 + uy * 3.2, y1 - uy * 9 - ux * 3.2]]), S.line(gx - uy * 9, gy + ux * 9, gx + uy * 9, gy - ux * 9, 4), S.line(x0 + ux * 3, y0 + uy * 3, gx, gy, 4), S.circle(x0 + ux * 2, y0 + uy * 2, 3.6));
};
const horse = S.poly([[14, 58], [20, 34], [28, 18], [32, 6], [37, 14], [47, 20], [58, 36], [54, 43], [46, 40], [38, 38], [40, 48], [44, 58]]);
const TROOPS = {
  militia: () => S.union(spear(32, 60, 32, 4), S.line(18, 46, 46, 46, 4)),
  spearmen: () => S.union(spear(10, 56, 54, 6), spear(54, 56, 10, 6)),
  swordsmen: () => S.union(sword(10, 56, 54, 8), sword(54, 56, 10, 8)),
  heavy_infantry: () => S.union(S.sub(S.rect(32, 32, 16, 24, 8), S.ring(32, 32, 7, 3)), S.line(32, 2, 32, 62, 3)),
  slingers: () => S.union(S.arc(32, 26, 18, 3.6, 0.1 * Math.PI, 1.35 * Math.PI), S.circle(48, 34, 7), S.line(16, 16, 28, 54, 3.4)),
  archers: () => S.union(S.arc(24, 32, 25, 4.4, -0.42 * Math.PI, 0.42 * Math.PI), S.line(31, 9, 31, 55, 1.8), spear(4, 32, 62, 32)),
  light_cavalry: () => S.sub(horse, S.circle(40, 24, 2.4)),
  shock_cavalry: () => S.union(S.sub(horse, S.circle(40, 24, 2.4)), spear(4, 60, 62, 4)),
};
// Banner marks of the other troops, from the same signs.
const TROOP_HORSE = () => S.sub(horse, S.circle(40, 24, 2.4));
const TROOP_JAVELINS = () => S.union(spear(6, 54, 48, 6), spear(20, 60, 60, 14), S.circle(22, 44, 8));
const TROOP_TOWER = () => S.sub(S.rect(24, 34, 14, 24, 8), S.ring(24, 34, 6, 3));
Object.assign(TROOPS, {
  light_infantry: () => S.union(spear(14, 60, 52, 4), S.sub(S.circle(26, 36, 13), S.circle(26, 36, 5))),
  pikemen: () => S.union(spear(10, 62, 22, 2), spear(26, 62, 38, 2), spear(42, 62, 54, 2)),
  javelineers: TROOP_JAVELINS,
  horse_archers: () => S.union(TROOP_HORSE(), S.arc(8, 24, 17, 3.6, -0.4 * Math.PI, 0.4 * Math.PI)),
  war_elephants: () => S.union(S.ellipse(38, 26, 20, 17), S.line(20, 32, 12, 46, 9), S.line(12, 46, 16, 60, 6), S.line(26, 42, 6, 38, 3.4), S.rect(30, 48, 5, 12), S.rect(50, 48, 5, 12)),
  chariots: () => S.union(S.poly([[8, 14], [42, 10], [46, 32], [12, 34]]), S.line(42, 30, 62, 24, 4), S.ring(28, 44, 15, 5), S.circle(28, 44, 4)),
  war_dogs: () => S.sub(S.poly([[6, 60], [10, 30], [20, 16], [17, 3], [31, 13], [44, 18], [61, 28], [58, 37], [43, 40], [38, 60]]), S.circle(35, 23, 2.4)),
  bodyguard: () => S.sub(S.ellipse(32, 32, 22, 28), S.poly([[32, 14], [37, 27], [50, 27], [40, 35], [44, 48], [32, 40], [20, 48], [24, 35], [14, 27], [27, 27]])),
  engineers: () => S.union(S.line(12, 60, 40, 22, 6), S.poly([[28, 12], [44, 2], [60, 22], [48, 32]])),
  ballista: () => S.union(S.poly([[24, 40], [40, 40], [52, 62], [12, 62]]), S.arc(32, 34, 26, 5, -0.88 * Math.PI, -0.12 * Math.PI), spear(32, 48, 32, 2)),
  hastati: () => S.union(TROOP_TOWER(), spear(50, 62, 50, 2)),
  principes: () => S.union(TROOP_TOWER(), sword(52, 62, 52, 4)),
  triarii: () => S.union(TROOP_TOWER(), spear(44, 62, 44, 2), spear(56, 62, 56, 2)),
  velites: TROOP_JAVELINS,
  samnite_warriors: () => S.union(S.poly([[6, 8], [42, 8], [37, 46], [24, 61], [11, 46]]), sword(54, 60, 54, 6)),
  mountain_infantry: () => S.union(S.poly([[1, 60], [20, 24], [31, 40], [43, 28], [63, 60]]), spear(30, 34, 52, 2)),
  hoplites: () => S.union(S.sub(S.circle(27, 34, 22), S.union(S.line(27, 22, 17, 46, 4), S.line(27, 22, 37, 46, 4))), spear(56, 62, 56, 2)),
  peltasts: () => S.union(S.sub(S.circle(24, 42, 17), S.circle(24, 22, 9)), spear(14, 60, 58, 6)),
  gaesatae: () => S.union(S.sub(S.ellipse(22, 32, 15, 27), S.line(22, 12, 22, 52, 3)), sword(50, 62, 50, 2)),
  noble_cavalry: () => TROOPS.shock_cavalry(),
  cretan_archers: () => TROOPS.archers(),
  balearic_slingers: () => TROOPS.slingers(),
  numidian_cavalry: () => S.union(TROOP_HORSE(), spear(2, 40, 26, 4)),
  iberian_swordsmen: () => S.union(S.poly([[34, 2], [50, 12], [56, 28], [52, 44], [44, 44], [46, 30], [38, 16]]), S.line(48, 46, 44, 60, 6), S.circle(20, 42, 13)),
  scythian_archers: () => TROOPS.horse_archers(),
  spartiates: () => S.union(S.sub(S.circle(27, 34, 23), S.poly([[24, 18], [30, 18], [43, 50], [35, 50], [27, 29], [19, 50], [11, 50]])), spear(56, 62, 56, 2)),
  sacred_band: () => S.union(S.sub(S.circle(20, 38, 17), S.circle(20, 38, 7)), S.sub(S.circle(42, 26, 17), S.circle(42, 26, 7)), spear(8, 14, 8, 1), spear(57, 62, 57, 4)),
  argive_thousand: () => S.union(S.sub(S.circle(24, 36, 21), S.circle(24, 36, 9)), spear(49, 62, 49, 2), spear(58, 62, 58, 2)),
  marines: () => TROOPS.light_infantry(),
  thessalian_cavalry: () => TROOPS.shock_cavalry(),
  companions: () => TROOPS.shock_cavalry(),
  phalangites: () => TROOPS.pikemen(),
  rhodian_slingers: () => TROOPS.slingers(),
  thracian_peltasts: () => TROOPS.peltasts(),
  cataphracts: () => S.union(S.sub(horse, S.union(S.circle(40, 24, 2.4), S.line(24, 40, 46, 30, 2), S.line(22, 48, 38, 42, 2))), spear(4, 60, 62, 4)),
  falxmen: () => S.union(S.arc(24, 28, 24, 6, -0.6 * Math.PI, 0.05 * Math.PI), S.line(47, 30, 30, 61, 5)),
  frame_spears: () => S.union(S.sub(S.poly([[20, 6], [36, 20], [36, 44], [20, 58], [4, 44], [4, 20]]), S.circle(20, 32, 5)), spear(50, 62, 50, 2)),
  libyan_spears: () => S.union(S.sub(S.circle(25, 34, 21), S.sub(S.poly([[25, 26], [36, 46], [14, 46]]), S.circle(25, 38, 2))), spear(55, 62, 55, 2)),
  camel_archers: () => S.union(S.poly([[8, 60], [10, 36], [20, 22], [30, 34], [40, 24], [46, 34], [50, 14], [62, 12], [60, 20], [55, 22], [52, 44], [46, 60], [41, 60], [41, 46], [18, 46], [14, 60]]), S.arc(14, 18, 14, 3.4, -0.45 * Math.PI, 0.45 * Math.PI)),
  persian_bows: () => TROOPS.archers(),
  equites: () => TROOPS.light_cavalry(),
  thureophoroi: () => S.union(S.sub(S.ellipse(24, 32, 15, 25), S.line(24, 14, 24, 50, 3.4)), sword(52, 62, 52, 4)),
  hypaspists: () => TROOPS.bodyguard(),
  machimoi: () => TROOPS.spearmen(),
  oathsworn: () => TROOPS.gaesatae(),
  painted_warriors: () => TROOPS.swordsmen(),
  soliferrum: TROOP_JAVELINS,
  retinue: () => TROOPS.bodyguard(),
  carthaginian_band: () => TROOPS.libyan_spears(),
  apple_bearers: () => S.union(S.sub(S.circle(24, 34, 20), S.circle(24, 34, 9)), spear(54, 52, 54, 2), S.circle(54, 57, 5)),
  scythed_chariots: () => S.union(TROOPS.chariots(), S.poly([[2, 44], [16, 40], [16, 48]]), S.poly([[62, 44], [44, 40], [44, 48]])),
  tarentine_cavalry: () => TROOPS.numidian_cavalry(),
});
for (const [key, shape] of Object.entries(TROOPS)) UI['troop_' + key] = () => mark(64, shape());

// Portraits of the great men: a struck bronze coin with a profile. Eight faces.
function coin(i) {
  const img = new Img(96, 96);
  img.paint(cov1(S.circle(48, 48, 46.5)), [24, 15, 8]);
  img.paint(cov1(S.circle(48, 48, 45)), (x, y) => mix(hex('#e6bf78'), hex('#7a5226'), clamp((x + y) / 180, 0, 1)));
  img.paint(cov1(S.circle(48, 48, 39)), (x, y) => mix(hex('#8d6433'), hex('#4c3218'), clamp((x + y) / 170 + (fbm(x * 0.1, y * 0.1, 7 + i, 3) - 0.5) * 0.3, 0, 1)));
  for (let k = 0; k < 40; k++) {
    const a = (k / 40) * Math.PI * 2;
    img.paint(cov1(S.circle(48 + Math.cos(a) * 42, 48 + Math.sin(a) * 42, 1.5)), hex('#f3d79a'), 0.9);
  }
  const r = rng(700 + i);
  const nose = 3 + r() * 4, brow = r() * 2, chin = r() * 3, up = r() * 3;
  const face = S.poly([[38, 22 - up], [54, 20 - up], [62, 27], [64 + brow, 36], [63, 40], [69 + nose * 0.6, 50], [64, 53], [66, 57], [64, 60], [65, 63], [62 + chin, 71], [54, 74], [50, 72], [52, 84], [28, 86], [33, 70], [28, 54], [28, 34]]);
  const light = (x, y) => mix(hex('#f6dca4'), hex('#a87a40'), clamp((x * 0.4 + y - 24) / 78, 0, 1));
  img.paint(cov1((x, y) => face(x - 2.2, y - 2.2)), [38, 23, 10], 0.75);
  img.paint(cov1(face), light);
  const dark = hex('#5c3c1c');
  img.paint(cov1(S.line(56, 38, 62, 38.5, 2)), dark);           // brow
  img.paint(cov1(S.ellipse(59, 42, 2.6, 1.7)), dark);            // eye
  img.paint(cov1(S.line(59, 59.5, 65, 59.5, 1.6)), dark);        // mouth
  img.paint(cov1(S.arc(43, 48, 4.5, 1.8, -0.6 * Math.PI, 0.7 * Math.PI)), dark); // ear
  const hair = (sd) => {
    img.paint(cov1(sd), (x, y) => (Math.sin(x * 0.9 + Math.sin(y * 0.5) * 2 + i) > 0.1 ? hex('#c2924e') : hex('#7c5427')));
  };
  if (i !== 3) hair(S.union(S.poly([[27, 60], [25, 36], [32, 22 - up], [46, 15 - up], [60, 21 - up], [61, 29], [50, 31], [44, 38], [38, 44], [37, 60]])));
  if (i === 1 || i === 4 || i === 6) hair(S.poly([[42, 56], [50, 62], [58, 64], [66, 63], [64, 76], [54, 82], [44, 76]])); // beard
  if (i === 2 || i === 5 || i === 0) { // laurel
    for (let k = 0; k < 7; k++) img.paint(cov1(S.ellipse(30 + k * 5, 33 - k * 2.1 - up * 0.4, 3.6, 2.1)), hex('#ffe9b0'), 1);
  }
  if (i === 7) { // helmet
    img.paint(cov1(S.poly([[25, 54], [24, 34], [32, 20], [48, 13], [62, 22], [65, 32], [48, 33], [44, 54]])), light);
    img.paint(cov1(S.line(25, 34, 65, 32, 2)), dark);
    img.paint(cov1(S.arc(44, 32, 23, 6, -0.95 * Math.PI, -0.2 * Math.PI)), hex('#ffe3a6'));
  }
  if (i === 3) img.paint(cov1(S.arc(44, 44, 15, 5, 0.6 * Math.PI, 1.05 * Math.PI)), hex('#c2924e'));
  return img;
}
for (let i = 0; i < 8; i++) UI['coin_' + (i + 1)] = () => coin(i);

UI.vignette = () =>
  new Img(64, 64).fill((x, y) => {
    const dx = Math.abs(x - 32) / 32, dy = Math.abs(y - 32) / 32;
    const d = Math.pow(Math.pow(dx, 4) + Math.pow(dy, 4), 0.25);
    return [20, 12, 6, smooth(0.55, 1.05, d) * 0.55];
  });
UI.title_bg = () => {
  // Menu backdrop: warm sky gradient with sun disc, hills and a colonnade silhouette.
  const w = 640, h = 360;
  const img = new Img(w, h).fill((x, y) => {
    const t = y / h;
    const sky = mix(hex('#f2c27a'), hex('#7a3b22'), Math.pow(t, 0.9));
    const n = fbm(x * 0.01, y * 0.02, 9, 4);
    return mix(sky, hex('#f8d9a0'), n * 0.18 * (1 - t));
  });
  img.paint(cov1(S.circle(92, 140, 46)), [255, 236, 190], 0.85);
  const hill = (seed, base, amp, col) =>
    img.paint((x, y) => clamp(y - (base - amp * fbm(x * 0.006, 0, seed, 3)), 0, 1), hex(col));
  hill(3, 250, 90, '#8a4a2a');
  hill(5, 290, 70, '#5e3220');
  // colonnade
  const cx = 170;
  const temple = S.union(
    S.poly([[cx - 110, 220], [cx, 178], [cx + 110, 220]]),
    S.rect(cx, 226, 112, 6),
    ...[0, 1, 2, 3, 4, 5, 6].map((i) => S.rect(cx - 90 + i * 30, 262, 7, 34)),
    S.rect(cx, 300, 118, 6),
    S.rect(cx, 312, 126, 6),
  );
  img.paint(cov1(temple), hex('#3a1e12'));
  img.paint((x, y) => clamp((y - 318) / 4, 0, 1), hex('#2c160c'));
  return img;
};

// ------------------------------------------------------------------ campaign maps
const MAP_W = 1280, MAP_H = 664;
const FRAME_W = 880, FRAME_H = 648; // where the provinces live, see LAYOUTS
// Coastlines as [longitude, latitude], traced coarsely by hand; which of them are playable land is
// said by the layout (`land`, the mainland by default).
const COAST = {
  mainland: [
    [-3, 39.6], [2.2, 41.3], [3.2, 41.9], [3.1, 42.5], [3.1, 43.1], [3.9, 43.5], [4.8, 43.35], [5.5, 43.2], [6.6, 43.1], [7.5, 43.78], [8.0, 43.88], [8.45, 44.28], [8.9, 44.41], [9.4, 44.25], [9.83, 44.05], [10.2, 43.92], [10.28, 43.55],
    [10.5, 43.1], [10.52, 42.93], [10.78, 42.88], [11.0, 42.58], [11.12, 42.38], [11.7, 42.25], [12.0, 42.02], [12.23, 41.73],
    [12.62, 41.45], [13.03, 41.23], [13.5, 41.23], [13.8, 41.1], [14.03, 40.8], [14.3, 40.84], [14.35, 40.58], [14.75, 40.66],
    [14.95, 40.25], [15.27, 40.02], [15.63, 40.05], [15.78, 39.7], [16.03, 39.3], [16.2, 38.85], [15.85, 38.63], [15.95, 38.4],
    [15.65, 38.22], [15.66, 37.96], [16.07, 37.93], [16.55, 38.38], [16.6, 38.78], [17.1, 38.92], [17.17, 39.3], [16.95, 39.5],
    [16.55, 39.7], [16.62, 40.0], [16.88, 40.38], [17.22, 40.47], [17.85, 40.27], [18.02, 39.95], [18.36, 39.8], [18.5, 40.13],
    [18.0, 40.65], [17.3, 40.97], [16.85, 41.13], [16.1, 41.4], [15.92, 41.6], [16.18, 41.78], [16.1, 41.93], [15.7, 41.92],
    [15.15, 41.93], [14.7, 42.1], [14.22, 42.48], [13.95, 42.85], [13.75, 43.3], [13.52, 43.62], [13.2, 43.72], [12.9, 43.92],
    [12.55, 44.07], [12.3, 44.35], [12.3, 44.8], [12.5, 44.95], [12.3, 45.25], [12.7, 45.5], [13.4, 45.72], [13.75, 45.6],
    [13.52, 45.45], [13.65, 45.05], [13.9, 44.8], [14.2, 45.1], [14.5, 45.3], [14.9, 45.0], [15.2, 44.3], [15.9, 43.7],
    [16.5, 43.5], [17.4, 43.0], [18.1, 42.6], [18.6, 42.35], [19.4, 41.85], [19.5, 41.3], [19.4, 40.6], [19.7, 40.1],
    [20.3, 39.6], [20.8, 39.0], [21.1, 38.4], [21.3, 38.2], [21.2, 37.7], [21.7, 36.8], [24, 36.4], [24, 48], [-3, 48],
  ],
  sicily: [[15.52, 38.25], [15.1, 38.13], [14.0, 38.03], [13.35, 38.2], [12.75, 38.16], [12.45, 37.8], [13.0, 37.5], [13.6, 37.25], [14.3, 37.0], [15.1, 36.68], [15.3, 37.05], [15.1, 37.5], [15.4, 38.0]],
  sardinia: [[9.2, 41.25], [9.6, 41.0], [9.8, 40.5], [9.65, 39.9], [9.55, 39.15], [9.0, 38.95], [8.6, 38.9], [8.4, 39.3], [8.5, 39.9], [8.35, 40.4], [8.2, 40.9], [8.8, 40.95]],
  corsica: [[9.42, 43.0], [9.55, 42.2], [9.35, 41.6], [9.15, 41.4], [8.8, 41.6], [8.6, 42.1], [8.7, 42.55], [9.3, 42.7]],
  corfu: [[19.65, 39.8], [19.95, 39.75], [20.05, 39.4], [19.85, 39.45]],
  elba: [[10.12, 42.82], [10.42, 42.87], [10.4, 42.72], [10.15, 42.72]],
};
const COAST_GREECE = {
  mainland: [
    [10, 48], [10, 45.5], [18.5, 42.4], [19.4, 42.0], [19.5, 41.6], [19.45, 41.3], [19.35, 40.9], [19.3, 40.45], [19.75, 40.1], [20.05, 39.8], [20.2, 39.55], [20.5, 39.25], [20.72, 39.0],
    [21.05, 39.03], [21.1, 38.9], [20.8, 38.85], [20.75, 38.72], [21.0, 38.6], [21.12, 38.33], [21.5, 38.36], [21.85, 38.42], [22.1, 38.42], [22.4, 38.38], [22.7, 38.33],
    [22.98, 38.22], [23.12, 38.12], [22.96, 37.99], [22.85, 37.96], [22.6, 38.05], [22.25, 38.16], [21.95, 38.26], [21.7, 38.2], [21.4, 38.2], [21.12, 37.9], [21.3, 37.65],
    [21.55, 37.48], [21.65, 37.25], [21.6, 36.95], [21.75, 36.75], [21.98, 36.78], [22.1, 37.02], [22.28, 36.75], [22.45, 36.4], [22.52, 36.6], [22.6, 36.8], [22.8, 36.78], [23.0, 36.58],
    [23.15, 36.43], [23.08, 36.75], [22.95, 37.1], [22.8, 37.4], [22.82, 37.55], [23.0, 37.45], [23.2, 37.27], [23.52, 37.4], [23.4, 37.6], [23.2, 37.68], [23.12, 37.8],
    [23.03, 37.9], [23.25, 37.96], [23.55, 38.0], [23.66, 37.9], [23.9, 37.7], [24.06, 37.62], [24.1, 37.9], [24.02, 38.15], [23.72, 38.33], [23.45, 38.42], [23.2, 38.64], [22.92, 38.78],
    [22.62, 38.84], [22.55, 38.9], [22.8, 38.92], [22.98, 39.0], [22.92, 39.2], [22.95, 39.33], [23.05, 39.28], [23.15, 39.12], [23.38, 39.15], [23.2, 39.45], [22.95, 39.75], [22.72, 40.0],
    [22.62, 40.3], [22.68, 40.48], [22.88, 40.58], [22.9, 40.42], [23.15, 40.28], [23.38, 40.2], [23.36, 39.98], [23.7, 39.9], [23.62, 40.12], [23.58, 40.26], [23.82, 40.14], [24.0, 39.92],
    [23.98, 40.2], [23.9, 40.36], [24.1, 40.3], [24.38, 40.12], [24.15, 40.42], [23.85, 40.6], [23.9, 40.76], [24.15, 40.72], [24.4, 40.9], [24.8, 40.83], [25.2, 40.93], [25.8, 40.84],
    [26.1, 40.73], [26.7, 40.5], [26.2, 40.06], [26.45, 40.2], [26.95, 40.45], [27.4, 40.65], [28, 40.95], [32, 41.2], [32, 48],
  ],
  // the strait is drawn wider than it is, or Euboea would grow together with Boeotia
  euboea: [[22.98, 38.93], [23.2, 39.02], [23.55, 39.05], [23.85, 38.78], [24.2, 38.7], [24.4, 38.4], [24.75, 38.2], [24.72, 37.97], [24.4, 38.0], [24.18, 38.28], [23.9, 38.45], [23.66, 38.55], [23.4, 38.74]],
  // islands that carry a province are drawn larger
  kerkyra: [[19.02, 39.95], [19.4, 40.02], [19.62, 39.75], [19.8, 39.4], [19.68, 39.22], [19.35, 39.35], [19.1, 39.65]],
  naxos: [[25.08, 37.42], [25.5, 37.5], [25.82, 37.25], [25.75, 36.9], [25.4, 36.75], [25.05, 36.95], [24.95, 37.2]],
  asia: [[26.15, 39.95], [26.1, 39.5], [26.6, 39.52], [26.9, 39.3], [26.75, 38.95], [26.95, 38.7], [26.45, 38.65], [26.3, 38.25], [26.8, 38.15], [27.2, 37.95], [27.1, 37.65], [27.25, 37.35], [27.4, 37.0], [27.3, 36.7], [28.2, 36.6], [32, 36], [32, 41], [29, 40.4], [27.5, 40.32], [26.75, 40.32]],
  italy: [[14, 41.6], [16.8, 41.15], [17.3, 40.97], [18.0, 40.65], [18.5, 40.13], [18.36, 39.8], [18.02, 39.95], [17.85, 40.27], [17.22, 40.47], [16.88, 40.38], [16.62, 40.0], [16.55, 39.7], [16.95, 39.5], [17.17, 39.3], [17.1, 38.92], [16.6, 38.78], [16.5, 38.4], [16.0, 37.93], [14, 37.9]],
  kephallenia: [[20.3, 38.32], [20.55, 38.48], [20.78, 38.2], [20.62, 38.05], [20.35, 38.1]],
  zakynthos: [[20.62, 37.9], [20.92, 37.85], [20.95, 37.65], [20.75, 37.68]],
  kythera: [[22.88, 36.33], [23.08, 36.28], [23.0, 36.1]],
  aigina: [[23.42, 37.79], [23.58, 37.77], [23.5, 37.65]],
  andros: [[24.72, 37.85], [25.05, 37.68], [24.88, 37.62]],
  delos: [[25.2, 37.68], [25.4, 37.68], [25.32, 37.58]],
  thera: [[25.35, 36.48], [25.52, 36.45], [25.42, 36.33]],
  melos: [[24.3, 36.78], [24.55, 36.75], [24.45, 36.64]],
  lesbos: [[25.8, 39.25], [26.25, 39.4], [26.5, 39.1], [26.15, 38.97], [25.88, 39.08]],
  chios: [[25.85, 38.58], [26.08, 38.5], [26.05, 38.2], [25.9, 38.25]],
  samos: [[26.5, 37.8], [26.95, 37.76], [26.7, 37.65]],
  lemnos: [[25.02, 39.98], [25.4, 40.0], [25.38, 39.8], [25.08, 39.8]],
  thasos: [[24.58, 40.72], [24.82, 40.68], [24.75, 40.55], [24.6, 40.58]],
  skyros: [[24.5, 39.0], [24.68, 38.88], [24.58, 38.78]],
  skiathos: [[23.6, 39.25], [23.85, 39.2], [23.7, 39.13]],
};
// The known world. Eurasia and Africa are one outline; the inner seas are cut out of it (`seas` of the layout).
const COAST_WORLD = {
  mainland: [
    [10.6, 57.7], [8.2, 57.1], [8.1, 55.5], [8.6, 54.3], [8.7, 53.9], [7.1, 53.6], [5.0, 53.2], [4.2, 52.0], [3.2, 51.4], [1.7, 50.9], [1.5, 50.1], [0.2, 49.6], [-1.2, 49.3], [-1.3, 49.7], [-1.9, 49.7], [-1.5, 48.65], [-3.0, 48.8], [-4.7, 48.5],
    [-4.4, 47.9], [-2.8, 47.5], [-2.0, 47.1], [-1.2, 46.0], [-1.3, 44.5], [-1.6, 43.4], [-3.8, 43.5], [-5.8, 43.65], [-8.0, 43.75], [-9.2, 43.1], [-8.8, 42.0], [-8.8, 40.5], [-9.5, 38.8], [-8.8, 38.3], [-8.9, 37.05], [-7.4, 37.15], [-6.4, 36.8], [-5.8, 36.35], [-5.2, 36.4],
    [-4.4, 36.7], [-2.2, 36.75], [-1.6, 37.4], [-0.7, 37.7], [0.2, 38.75], [-0.3, 39.4], [0.6, 40.6], [2.1, 41.3], [3.2, 41.95], [3.05, 42.6], [3.3, 43.25], [4.3, 43.45], [5.3, 43.3], [6.5, 43.15], [7.5, 43.8], [8.9, 44.4], [10.2, 43.9],
    [10.5, 43.0], [11.2, 42.4], [12.3, 41.7], [13.6, 41.2], [14.4, 40.7], [15.3, 40.05], [15.9, 39.5], [16.1, 38.9], [15.8, 38.35], [16.2, 38.1], [16.6, 38.6], [17.1, 39.0], [16.6, 39.75], [17.0, 40.5], [17.9, 40.3], [18.3, 39.85], [18.4, 40.2],
    [17.5, 40.9], [16.0, 41.45], [16.1, 41.85], [15.2, 41.95], [14.0, 42.7], [13.5, 43.6], [12.4, 44.25], [12.4, 45.2], [13.6, 45.7], [13.7, 44.95], [14.3, 45.2], [15.2, 44.2], [16.5, 43.4], [18.2, 42.5], [19.4, 41.8], [19.4, 40.5], [20.3, 39.5],
    [21.0, 38.8], [21.1, 38.4], [21.2, 37.7], [21.7, 36.85], [22.4, 36.4], [23.1, 36.5], [22.9, 37.2], [23.4, 37.3], [23.2, 37.75], [24.1, 37.6], [24.2, 38.2], [23.2, 38.9], [22.9, 39.3], [22.7, 40.2], [22.9, 40.5], [23.7, 40.0], [24.3, 40.2],
    [23.9, 40.7], [25.0, 40.9], [26.1, 40.65], [26.2, 40.1], [26.4, 39.9], [26.1, 39.5], [26.9, 39.2], [26.8, 38.5], [26.4, 38.2], [27.2, 37.7], [27.4, 37.0], [28.2, 36.7], [29.2, 36.3], [30.5, 36.5], [30.8, 36.85], [32.0, 36.5], [32.9, 36.05],
    [34.0, 36.3], [35.4, 36.6], [36.1, 36.7], [35.9, 35.9], [35.9, 34.8], [35.4, 33.8], [34.9, 32.5], [34.3, 31.3], [33.0, 31.1], [31.8, 31.5], [30.2, 31.2], [29.0, 30.85], [27.2, 31.35], [25.2, 31.6], [23.2, 32.3], [21.7, 32.95], [20.1, 32.2],
    [20.0, 31.0], [19.0, 30.35], [17.5, 30.9], [15.6, 31.6], [15.2, 32.35], [13.2, 32.9], [11.2, 33.2], [10.1, 33.9], [10.5, 34.7], [11.0, 35.4], [10.5, 36.3], [11.0, 37.0], [9.8, 37.2], [7.5, 37.0], [5.0, 36.8], [2.5, 36.6], [0, 35.9], [-2.0, 35.1],
    [-3.0, 35.2], [-5.2, 35.1], [-5.9, 35.4], [-6.5, 34.6], [-7.6, 33.6], [-9.3, 32.4], [-9.8, 30.5], [-11.5, 28.5], [-13, 27.5], [-20, 20], [-20, 10], [80, 10], [80, 70], [24, 70], [24, 57], [24.4, 57.2], [23.5, 57.0], [21.5, 57.4],
    [21.0, 56.0], [20.0, 54.8], [18.7, 54.5], [16.5, 54.4], [14.2, 54.0], [12.3, 54.3], [10.9, 54.1], [10.3, 55.3],
  ],
  britain: [[-5.6, 50.1], [-3.5, 50.3], [-1.2, 50.75], [0.9, 51.2], [0.9, 51.7], [1.7, 52.6], [0.3, 53.0], [-0.2, 54.2], [-1.6, 55.2], [-2.2, 56.0], [-2.1, 57.5], [-4, 58.5], [-6, 57.5], [-5.3, 55.7], [-3.2, 54.9], [-3.0, 53.6], [-4.5, 53.2], [-4.6, 52.0], [-5.1, 51.7], [-3.0, 51.4], [-4.3, 51.1]],
  ireland: [[-6.4, 52.2], [-10, 51.6], [-9.9, 53.4], [-8.4, 55.1], [-6.5, 55.2], [-6.0, 54.4], [-6.3, 53.3]],
  // islands that carry a province are drawn larger than they are and a little off the straits
  sicily: [[15.6, 38.05], [14.0, 38.05], [12.3, 38.15], [12.1, 37.6], [13.2, 37.0], [14.4, 36.55], [15.3, 36.45], [15.4, 37.2]],
  sardinia: [[9.2, 41.4], [9.9, 40.9], [9.9, 39.2], [9.0, 38.7], [8.2, 38.9], [8.1, 40.9]],
  balearis: [[1.5, 39.8], [2.8, 40.4], [4.4, 40.0], [3.8, 39.1], [2.3, 38.9]],
  creta: [[23.3, 35.75], [24.8, 35.65], [26.5, 35.45], [26.4, 34.85], [24.8, 34.6], [23.3, 34.95]],
  cyprus: [[31.9, 35.1], [32.9, 35.6], [34.7, 35.85], [34.4, 35.0], [33.2, 34.3], [32.2, 34.45]],
  corsica: [[9.42, 43.0], [9.55, 42.2], [9.35, 41.75], [9.0, 41.75], [8.6, 42.1], [8.7, 42.55]],
  rhodes: [[27.7, 36.25], [28.2, 36.45], [28.0, 35.9]],
  scandinavia: [[11, 60], [11.3, 58.5], [12.8, 56.2], [13, 55.4], [14.3, 55.5], [16.0, 56.3], [16.6, 57.5], [17, 60]],
  seland: [[11, 55.7], [12.4, 56.0], [12.2, 55.0], [11.2, 55.2]],
};
const SEAS_WORLD = [
  [[28.1, 41.7], [27.7, 42.6], [28.5, 43.6], [29.7, 45.0], [30.8, 46.3], [32.0, 46.2], [33.4, 46.0], [32.6, 45.4], [33.6, 44.5], [35.2, 45.0], [36.5, 45.1], [37.3, 44.8], [39.2, 43.8], [41.4, 42.4], [41.6, 41.6], [39.5, 41.0], [37.2, 41.1], [36.0, 41.7], [34.9, 42.05], [33.3, 42.0], [31.3, 41.3], [29.3, 41.2]],
  [[35.0, 46.3], [37.5, 47.1], [39.2, 47.2], [38.0, 46.4], [37.6, 45.6], [36.7, 45.4], [35.3, 45.4]],
  [[27.1, 40.45], [27.5, 40.95], [28.9, 41.0], [29.5, 40.75], [28.0, 40.35]],
  [[47.0, 45.0], [48.0, 46.0], [51.0, 46.9], [53.0, 46.4], [51.2, 45.0], [50.4, 44.4], [51.8, 43.2], [52.8, 41.6], [53.0, 40.0], [53.9, 38.0], [53.9, 36.9], [51.5, 36.65], [49.5, 37.4], [48.9, 38.4], [49.4, 40.3], [48.5, 41.8], [47.5, 43.0]],
  [[48.0, 30.2], [49.5, 30.1], [50.8, 29.0], [52.5, 27.6], [54.5, 26.6], [56.4, 27.1], [57.0, 26.7], [58.5, 25.6], [61.6, 25.1], [66.5, 25.3], [70, 24], [70, 12], [59.5, 21], [58.6, 23.6], [56.5, 24.7], [56.2, 26.1], [54.5, 24.3], [51.8, 24.4], [51.4, 25.9], [50.1, 26.5], [48.5, 28.3]],
  [[32.5, 29.9], [33.5, 28.2], [34.4, 27.9], [34.9, 29.4], [35.1, 28.1], [36.9, 25.8], [38.5, 23.5], [39.2, 21.2], [40, 18], [37, 18], [37.2, 21.0], [35.5, 23.9], [34.0, 26.5], [32.4, 29.0]],
  [[58.6, 44.5], [60.3, 46.3], [61.4, 45], [60, 43.8]],
];
const lerpKnots = (knots, v) => {
  let i = 1;
  while (i < knots.length - 1 && v > knots[i][0]) i++;
  const [v0, p0] = knots[i - 1], [v1, p1] = knots[i];
  return p0 + ((v - v0) / (v1 - v0)) * (p1 - p0);
};
// Per map: projection knots [degree, pixel], province sites near their real places (spread out
// where the real towns are too close), playable part of the mainland and client label scale.
const LAYOUTS = {
  // the whole peninsula; the sparse north is compressed to leave room for the crowded south
  italy_slice: {
    lon: [[7.3, 0], [10, 120], [18.75, 880]],
    lat: [[37.7, 648], [44.2, 112], [46.2, 0]],
    // Provinces are laid out in their own 880x648 frame, which sits here on the wide map: there is room
    // to the west and east for the cards that float over the sea, and the borders never move.
    ox: 346, oy: 8,
    rivers: [
      [[7.7, 44.9], [8.6, 45.05], [9.6, 45.02], [10.6, 44.98], [11.5, 44.95], [12.4, 44.95]],
      [[12.05, 43.7], [12.35, 43.2], [12.35, 42.75], [12.65, 42.35], [12.5, 41.95], [12.25, 41.72]],
      [[11.7, 43.75], [11.25, 43.77], [10.7, 43.68], [10.28, 43.68]],
      [[14.35, 41.45], [14.3, 41.2], [13.95, 41.03]],
      [[15.3, 41.0], [15.8, 41.2], [16.2, 41.35]],
      [[15.9, 40.4], [16.5, 40.35], [16.85, 40.3]],
    ],
    fat: 9, relax: 14, ui: 0.78, snowLine: [41.6, 44.6],
    waters: [['tyrrhenian', 650, 480, 250, 24], ['adriatic', 960, 190, 230, 31], ['ligurian', 300, 250, 130, 0], ['ionian', 1170, 560, 150, 0]],
    lanes: [
      [[520, 330], [560, 420], [700, 470], [820, 505], [760, 560], [580, 590], [505, 480]],
      [[320, 300], [255, 290], [225, 400], [290, 620], [345, 600], [340, 420]],
      [[740, 95], [850, 140], [960, 235], [1100, 310], [1210, 370], [1090, 325], [950, 250], [830, 170]],
    ],
    // label shifts in pixels where names and army tokens would collide
    nudge: { mediolanum: [0, 8], bovianum: [8, -9], beneventum: [16, 2], caudium: [-14, 14], paestum: [-16, 8], volcei: [-2, 2], ostia: [0, 5],
      potentia: [6, -12], metapontum: [-12, 20], tarentum: [2, -8], brundisium: [14, 14], hydruntum: [2, 10], grumentum: [6, 16], veii: [2, 8], tarquinii: [0, 4] },
    playable: (lon, lat) => Math.min((45.95 - lat) * 60, lat > 44.75 ? (12.75 - lon) * 60 : 99, lat > 42.2 ? (14.9 - lon) * 60 : 99),
    sites: {
      mediolanum: [9.6, 45.4], laumellum: [8.5, 44.8], ariminum: [11.7, 44.5], senagallia: [12.7, 43.75], ankona: [13.4, 43.2],
      pisae: [10.5, 43.9], volaterrae: [11.0, 43.2], clusium: [12.0, 43.2], tarquinii: [11.6, 42.6], caere: [12.15, 42.2],
      veii: [12.75, 42.6], roma: [12.75, 41.95], ostia: [12.65, 41.5], tibur: [13.4, 42.2], capua: [13.9, 41.3],
      aesernia: [14.1, 41.95], bovianum: [14.9, 42.0], luceria: [15.6, 41.55], beneventum: [14.75, 41.25], caudium: [14.5, 40.6],
      paestum: [15.2, 40.35], volcei: [15.6, 40.75], potentia: [16.1, 40.95], grumentum: [16.1, 40.35], consilinum: [16.0, 39.6],
      metapontum: [16.8, 40.6], tarentum: [17.35, 40.65], brundisium: [17.9, 40.55], hydruntum: [18.25, 40.1], thourioi: [16.5, 38.9],
    },
  },
  // Hellas from Laconia to Macedonia; the crowded south is stretched
  greece: {
    lon: [[18.4, 0], [21, 215], [22.2, 372], [24.1, 685], [26, 880]],
    lat: [[36.3, 648], [37.9, 422], [39.0, 236], [40.1, 110], [41.4, 0]],
    ox: 200, oy: 8,
    coast: COAST_GREECE, land: ['mainland', 'euboea', 'kerkyra', 'naxos'], rough: 17, grain: 0.085,
    // roads over the water: provinces that ships join
    ferries: [['chalkis', 'thebai'], ['chalkis', 'opous'], ['karystos', 'athenai'], ['naxos', 'karystos'], ['naxos', 'epidauros'], ['naxos', 'gytheion'],
      ['kerkyra', 'buthroton'], ['kerkyra', 'ambrakia'], ['patrai', 'naupaktos'], ['patrai', 'stratos']],
    rivers: [
      [[21.3, 39.75], [21.75, 39.55], [22.2, 39.6], [22.55, 39.85], [22.72, 39.98]],
      [[21.4, 39.6], [21.45, 39.2], [21.35, 38.8], [21.15, 38.4]],
      [[21.2, 40.4], [21.75, 40.15], [22.1, 40.3], [22.62, 40.45]],
      [[22.5, 41.4], [22.55, 41.0], [22.75, 40.6]],
      [[23.3, 41.4], [23.45, 41.05], [23.88, 40.75]],
      [[22.15, 37.35], [21.85, 37.5], [21.45, 37.6]],
      [[22.3, 37.3], [22.5, 37.0], [22.72, 36.8]],
    ],
    fat: 2, relax: 6, ui: 0.78, snowLine: [38.6, 40.9],
    waters: [['aegean', 1010, 290, 210, 62], ['ionian', 250, 480, 190, 52], ['cretan', 870, 622, 150, 0]],
    lanes: [
      [[130, 420], [240, 450], [330, 540], [260, 625], [120, 610]],
      [[880, 175], [945, 185], [1000, 250], [1030, 330], [1055, 430], [1000, 420], [985, 330], [975, 240]],
      [[770, 640], [830, 545], [880, 545], [890, 640]],
    ],
    nudge: {},
    playable: (lon, lat) => Math.min((41.22 - lat) * 100, (40.15 + clamp((lon - 20.5) * 0.9, 0, 1.2) - lat) * 85, lat > 40.5 ? (24.42 - lon) * 125 : 99),
    sites: {
      athenai: [23.85, 38.02], megara: [23.4, 38.08], chalkis: [23.75, 38.72], karystos: [24.45, 38.2], naxos: [25.4, 37.15],
      sparte: [22.4, 37.0], gytheion: [22.85, 36.85], messene: [21.9, 37.1], tegea: [22.35, 37.45], olympia: [21.6, 37.75],
      thebai: [23.35, 38.36], orchomenos: [22.9, 38.42], delphoi: [22.45, 38.55], opous: [22.95, 38.7], naupaktos: [21.95, 38.6],
      argos: [22.75, 37.6], korinthos: [22.85, 37.85], sikyon: [22.4, 37.95], epidauros: [23.2, 37.5], patrai: [21.8, 38.05],
      pherai: [22.75, 39.35], larissa: [22.5, 39.7], pharsalos: [22.3, 39.25], trikka: [21.75, 39.6], lamia: [22.3, 38.95],
      pella: [22.45, 40.85], aigai: [22.35, 40.3], lynkos: [21.6, 40.8], olynthos: [23.4, 40.45], amphipolis: [23.8, 40.9],
      dodone: [20.85, 39.65], buthroton: [20.25, 39.9], kerkyra: [19.42, 39.65], ambrakia: [21.1, 39.2], stratos: [21.35, 38.7],
    },
  },
  // from Hibernia to Aria; the Mediterranean is stretched, the steppe and the deserts are pressed together
  oikumene: {
    size: [2560, 1328],
    lon: [[-11, 0], [0, 307], [7, 522], [19, 1149], [28, 1515], [45, 2064], [66, 2560]],
    lat: [[22.5, 1328], [35, 967], [47, 303], [57, 0]],
    ox: 0, oy: 0,
    coast: COAST_WORLD, seas: SEAS_WORLD, land: ['mainland', 'britain', 'ireland', 'sicily', 'sardinia', 'corsica', 'balearis', 'creta', 'cyprus'], rough: 13, grain: 0.07,
    compass: [125, 392],
    // south of this line there is sand instead of woods; snow comes only north of the other
    desert: [[-12, 32.6], [2, 34.2], [12, 33.6], [36, 32.2], [41, 34.4], [47, 31], [50, 28.5], [66, 27]], snowLine: [42, 48.5],
    waters: [['ocean', 95, 500, 200, 80], ['tyrrhenian', 795, 722, 170, 24], ['iberian', 480, 880, 150, 0], ['inner', 1090, 940, 330, 6], ['adriatic', 990, 530, 170, 36], ['aegean', 1400, 700, 90, 70], ['euxine', 1720, 545, 270, 0], ['caspian', 2205, 610, 250, 84], ['germanic', 420, 40, 170, 0], ['suebian', 990, 45, 190, 0], ['erythraean', 1770, 1235, 120, 50], ['persian', 2235, 1185, 100, 48]],
    ferries: [['cantium', 'belgica'], ['dumnonia', 'armorica'], ['hibernia', 'brigantia'], ['hibernia', 'dumnonia'], ['gades', 'tingis'], ['balearis', 'edetania'], ['balearis', 'icosium'], ['sardinia', 'latium'], ['corsica', 'sardinia'], ['corsica', 'liguria'], ['sardinia', 'zeugitana'],
      ['lilybaeum', 'zeugitana'], ['syracusae', 'bruttium'], ['tarentum', 'ambracia'], ['creta', 'laconia'], ['creta', 'cyrenaica'], ['cyprus', 'cilicia'], ['cyprus', 'antiocheia'], ['attica', 'lydia'], ['thebais', 'hegra']],
    rivers: [
      [[-6.3, 42.9], [-4.0, 41.7], [-6.5, 41.1], [-8.6, 41.1]], [[-3.5, 38.0], [-5.0, 37.7], [-6.2, 37.0]], [[-3.5, 42.9], [-1.0, 41.6], [0.7, 40.8]],
      [[4.0, 44.9], [3.1, 46.8], [1.2, 47.6], [-1.8, 47.3]], [[4.6, 47.6], [2.6, 48.8], [0.4, 49.4]], [[6.0, 46.2], [4.8, 45.6], [4.7, 43.6]], [[8.4, 47.4], [7.7, 48.6], [7.2, 50.6], [6.0, 51.8], [4.4, 52.0]],
      [[7.2, 45.0], [9.5, 45.05], [12.2, 44.95]], [[15.6, 50.4], [13.6, 51.2], [11.4, 53.0], [9.0, 53.9]], [[18.2, 49.8], [17.0, 51.3], [14.5, 52.8], [14.4, 53.9]], [[19.4, 49.9], [21.4, 51.0], [19.0, 53.0], [18.9, 54.3]],
      [[8.6, 48.1], [12.0, 48.8], [16.5, 48.2], [18.9, 47.4], [19.2, 45.4], [21.8, 44.7], [25.5, 43.8], [27.8, 44.6], [29.5, 45.3]], [[24.0, 49.4], [27.6, 48.2], [30.4, 46.4]], [[31.4, 52.0], [32.2, 49.6], [35.0, 48.4], [33.2, 46.7]],
      [[39.5, 51.5], [42.6, 49.0], [39.8, 47.3]], [[47.0, 52.0], [45.4, 49.6], [47.8, 46.2]], [[42.8, 41.6], [45.6, 41.4], [47.6, 40.2], [49.2, 39.4]],
      [[38.6, 39.6], [38.2, 37.8], [38.0, 36.4], [40.6, 35.0], [43.2, 33.6], [45.6, 31.6], [47.9, 30.4]], [[40.0, 38.2], [42.4, 37.2], [43.6, 35.4], [44.6, 33.2], [46.6, 32.0], [47.9, 30.4]],
      [[32.8, 22.6], [32.9, 24.6], [32.0, 26.4], [30.9, 28.6], [31.2, 30.2], [30.6, 31.3]], [[62.0, 37.0], [62.6, 38.4]], [[66, 38.6], [63.0, 40.6], [60.4, 43.6]],
    ],
    fat: 1, relax: 5, ui: 0.78,
    lanes: [
      [[1113, 790], [1157, 878], [1230, 956], [1097, 995], [1014, 956], [1055, 856]],
      [[1618, 491], [1721, 502], [1825, 524], [1890, 568], [1789, 546], [1660, 524]],
      [[491, 590], [504, 718], [479, 801], [344, 833], [473, 778], [468, 635]],
      [[27, 285], [140, 296], [206, 370], [167, 424], [27, 414]],
      [[1567, 978], [1612, 1007], [1677, 1024], [1596, 1036], [1528, 1012]],
      [[2196, 580], [2206, 690], [2215, 778], [2203, 679]],
    ],
    nudge: {},
    playable: (lon, lat) => Math.min(
      (lerpKnots([[-12, 55.9], [0, 55.9], [8, 54.8], [22, 55.2], [30, 50.5], [44, 50.2], [47, 45.5], [49, 42.4], [54, 40.2], [66, 40.0]], lon) - lat) * 26,
      (lat - lerpKnots([[-10, 31.8], [3, 31.2], [12, 30.2], [25, 28.8], [28.5, 23.4], [36, 23.0], [46, 24.2], [50, 24.6], [66, 24.8]], lon)) * 26,
      (64.6 - lon) * 19, lon > 22 && lon < 31 && lat > 49 ? (51.6 - lat) * 26 : 99),
    sites: {
      latium: [12.9, 41.75], etruria: [11.3, 43.2], picenum: [13.1, 43.05], samnium: [14.7, 41.75], campania: [14.5, 40.95], apulia: [15.9, 41.4],
      zeugitana: [9.9, 36.6], byzacium: [9.9, 35], tripolis: [13, 32.2], lilybaeum: [13.1, 37.35], sardinia: [9, 39.9], balearis: [2.9, 39.6], gades: [-5.4, 37.1], syrtis: [17.4, 31], corsica: [9.1, 42.2], mastia: [-1.7, 38],
      cirta: [6.4, 36.1], siga: [0.6, 35.5], volubilis: [-5, 33.9], gaetulia: [2.6, 33.2], tingis: [-5.5, 35.3], icosium: [3.8, 36.4], capsa: [7.9, 33.9],
      numantia: [-2.6, 41.4], carpetania: [-4.1, 39.4], lusitania: [-8, 39.3], gallaecia: [-7.5, 42.5], edetania: [-0.8, 39.4], ilergetia: [1.2, 41.6], cantabria: [-4.4, 43], vasconia: [-1.3, 42.8], oretania: [-3.9, 38.4],
      arvernia: [3, 45.5], aeduia: [4.6, 47], aquitania: [0, 44.4], massalia: [5, 43.9], armorica: [-2, 48.2], carnutia: [1.2, 48.2], insubria: [9.4, 45.5], venetia: [11.9, 45.7], liguria: [8.4, 44.4], helvetia: [7.6, 46.9], tolosa: [1.7, 43.4],
      cantium: [0, 51.5], dumnonia: [-3.4, 50.9], brigantia: [-2, 54.2], hibernia: [-7.3, 54], icenia: [0.6, 52.7], caledonia: [-3.7, 55.4], mumonia: [-8.6, 52.3],
      suebia: [12.6, 52], belgica: [4.8, 50.3], cheruscia: [9.2, 52.1], gothonia: [18.8, 53.6], boiohaemum: [14.6, 49.8], batavia: [6.2, 52.5], chattia: [9.3, 50.4], langobardia: [11, 53.6], lugia: [18, 51.2], veneda: [22.6, 52.4],
      sarmizegetusa: [23.3, 45.9], pannonia: [17.8, 46.8], noricum: [13.2, 47.4], getia: [27.4, 44.8], bastarnia: [24.6, 48.9], scordiscia: [20.4, 44.6], costobocia: [26.6, 47.2], triballia: [23.8, 43.7], raetia: [10.9, 47.3],
      scythia: [33.4, 47.6], olbia: [30.6, 47.4], bosporos: [34.4, 45.4], sarmatia: [42.6, 47.9], maeotia: [40.4, 45.2], tyras: [29, 46.6], gelonia: [35.6, 49.6], tanais: [38.6, 47.6],
      pella: [21.9, 41], thessalia: [22.1, 39.5], paeonia: [21.8, 42.6], thracia: [25.4, 41.7], chalcidice: [23.6, 40.7], byzantion: [28, 41.5],
      achaia: [21.8, 37.7], attica: [23.6, 38.2], aetolia: [21.6, 38.7], creta: [24.9, 35.2], laconia: [22.6, 36.9],
      ambracia: [20.6, 39.7], illyria: [19.6, 41.9], dalmatia: [17.6, 43.9], tarentum: [17, 40.6], syracusae: [14.7, 37.4], liburnia: [15.7, 45.1], bruttium: [16.4, 39.1],
      amaseia: [36.6, 40.7], paphlagonia: [33.4, 41.4], bithynia: [30.4, 40.4], galatia: [32.6, 39.6], colchis: [42.2, 42.3], trapezus: [39.7, 40.7],
      alexandria: [30.3, 30.5], memphis: [30.6, 28.4], thebais: [32.2, 25.7], cyrenaica: [21.7, 31.8], marmarica: [26.2, 30.6], judaea: [35.3, 31.7], cyprus: [33.3, 35.1], lycia: [29.7, 36.9], berenice: [34.4, 24.4], sinai: [33.6, 30], phoenicia: [35.8, 33.7],
      antiocheia: [36.8, 35.4], cilicia: [34.2, 37.2], phrygia: [30.4, 38.6], lydia: [27.9, 38.3], cappadocia: [36.4, 38.7], osrhoene: [40.4, 35.9], babylonia: [44.2, 32.9], mysia: [27.9, 39.8], assyria: [43.4, 36.2], characene: [46.8, 30.7],
      armavir: [43.7, 40.1], sophene: [40, 38.6], iberia: [45.2, 41.9], albania: [47.4, 40.6], vaspurakan: [43.6, 38.5], taik: [41.7, 40.4],
      ecbatana: [48.4, 35], atropatene: [46.8, 37.6], susiana: [49, 31.8], persis: [53, 29.7], carmania: [58, 29], rhagae: [51.2, 35.2], aspadana: [51.9, 32.6], gedrosia: [61.8, 27.4],
      nisa: [57.6, 38], hyrcania: [54.4, 36.4], aria: [61.6, 34.6], margiana: [62, 38], drangiana: [62, 31.2], dahae: [55.6, 39.4], bactria: [63.6, 36.4],
      petra: [36.3, 29.9], palmyrene: [39.6, 32.8], hegra: [38.8, 25.6], gerrha: [47.6, 27.4], dumatha: [40.8, 30], nefud: [43.4, 27.6], madiana: [36.3, 27.9],
    },
  },
  // the short campaign: Latium, Campania and Samnium between the two seas
};

const TERRAIN_INK = hex('#5e4a32');

// Signed distance to a polygon in pixels, positive inside.
// Far away (more than any effect reaches) the distance to its box will do.
function polyDist(poly, x, y) {
  const b = poly.box || (poly.box = [0, 1].flatMap((i) => [Math.min(...poly.map((p) => p[i])), Math.max(...poly.map((p) => p[i]))]));
  const far = Math.max(b[0] - x, x - b[1], b[2] - y, y - b[3]);
  if (far > 170) return -far;
  let d = Infinity, inside = false;
  for (let i = 0, j = poly.length - 1; i < poly.length; j = i++) {
    const [ax, ay] = poly[j], [bx, by] = poly[i];
    const ex = bx - ax, ey = by - ay;
    const h = clamp(((x - ax) * ex + (y - ay) * ey) / (ex * ex + ey * ey), 0, 1);
    d = Math.min(d, (x - ax - ex * h) ** 2 + (y - ay - ey * h) ** 2);
    if ((ay > y) !== (by > y) && x < ((bx - ax) * (y - ay)) / (by - ay) + ax) inside = !inside;
  }
  return Math.sqrt(d) * (inside ? 1 : -1);
}

// Grows provinces from their sites over playable land; uneven ground makes borders meander.
function growProvinces(sites, playable, W, H, ox, oy) {
  const owner = new Int16Array(W * H).fill(-1);
  const dist = new Float64Array(W * H).fill(Infinity);
  const heapK = [], heapD = [];
  const push = (k, d) => {
    let i = heapK.length;
    heapK.push(k); heapD.push(d);
    while (i > 0) {
      const p = (i - 1) >> 1;
      if (heapD[p] <= d) break;
      heapK[i] = heapK[p]; heapD[i] = heapD[p]; i = p;
    }
    heapK[i] = k; heapD[i] = d;
  };
  const pop = () => {
    const k = heapK[0], d = heapD[0], lk = heapK.pop(), ld = heapD.pop(), n = heapK.length;
    if (n) {
      let i = 0;
      for (;;) {
        let c = 2 * i + 1;
        if (c >= n) break;
        if (c + 1 < n && heapD[c + 1] < heapD[c]) c++;
        if (heapD[c] >= ld) break;
        heapK[i] = heapK[c]; heapD[i] = heapD[c]; i = c;
      }
      heapK[i] = lk; heapD[i] = ld;
    }
    return [k, d];
  };
  sites.forEach(([x, y], i) => {
    const k = Math.floor(y) * W + Math.floor(x);
    dist[k] = 0; owner[k] = i;
    push(k, 0);
  });
  while (heapK.length) {
    const [k, d] = pop();
    if (d > dist[k]) continue;
    const x = k % W, y = (k / W) | 0;
    for (let dy = -1; dy <= 1; dy++) {
      for (let dx = -1; dx <= 1; dx++) {
        if ((!dx && !dy) || x + dx < 0 || y + dy < 0 || x + dx >= W || y + dy >= H) continue;
        const q = k + dy * W + dx;
        if (playable[q] <= 0) continue;
        const nd = d + (dx && dy ? 1.4142 : 1) * (0.6 + 0.9 * vnoise((x + dx - ox) * 0.045, (y + dy - oy) * 0.045, 31));
        if (nd < dist[q]) { dist[q] = nd; owner[q] = owner[k]; push(q, nd); }
      }
    }
  }
  return owner;
}

function buildMap(name, scenario) {
  const provs = scenario.provinces;
  const n = provs.length;
  const L = LAYOUTS[name];
  const [W, H] = L.size || [MAP_W, MAP_H];
  const [frameW, frameH] = L.size || [FRAME_W, FRAME_H];
  const project = ([lon, lat]) => [lerpKnots(L.lon, lon) + L.ox, lerpKnots(L.lat, lat) + L.oy];
  const invert = (knots) => knots.map(([v, p]) => [p, v]).sort((p, q) => p[0] - q[0]);
  const lonOf = invert(L.lon), latOf = invert(L.lat);
  const coast = L.coast || COAST, playableLand = L.land || ['mainland'];
  const polys = Object.entries(coast).map(([key, c]) => [playableLand.includes(key), c.map(project)]).sort((p, q) => q[0] - p[0]);
  const mains = polys.filter((p) => p[0]).length;
  const seas = (L.seas || []).map((c) => c.map(project));
  // land = signed distance to any coast; play = signed distance to the part divided into provinces
  const land = new Float32Array(W * H), play = new Float32Array(W * H);
  for (let y = 0; y < H; y++) {
    for (let x = 0; x < W; x++) {
      const k = y * W + x;
      const fx = x - L.ox, fy = y - L.oy;
      const rough = (fbm(fx * (L.grain || 0.045), fy * (L.grain || 0.045), 77, 4) - 0.5) * (L.rough || 16) + L.fat;
      let main = -Infinity;
      for (let i = 0; i < mains; i++) main = Math.max(main, polyDist(polys[i][1], x + 0.5, y + 0.5) + rough);
      for (const sea of seas) main = Math.min(main, -polyDist(sea, x + 0.5, y + 0.5) + rough);
      let any = main;
      for (let i = mains; i < polys.length; i++) any = Math.max(any, polyDist(polys[i][1], x + 0.5, y + 0.5) + rough - L.fat);
      land[k] = any;
      const wobble = (fbm(fx * 0.03, fy * 0.03, 78, 3) - 0.5) * 36;
      const inFrame = fx >= 0 && fy >= 0 && fx < frameW && fy < frameH;
      const side = fx - 19;  // the western limit of the provinces is as uneven as the other ones
      play[k] = inFrame ? Math.min(main, Math.min(side, L.playable(lerpKnots(lonOf, fx), lerpKnots(latOf, fy))) + wobble) : -1;
    }
  }
  const degrees = (x, y) => [lerpKnots(lonOf, x - L.ox), lerpKnots(latOf, y - L.oy)];
  // 0 in the green land, 1 in the sands
  const sand = (x, y) => {
    if (!L.desert) return 0;
    const [lon, lat] = degrees(x, y);
    return smooth(-0.6, 1.4, lerpKnots(L.desert, lon) - lat + (fbm(x * 0.02, y * 0.02, 88, 3) - 0.5) * 2.4);
  };
  const start = provs.map((p) => {
    if (!L.sites[p.key]) throw new Error(`${name}: no map site for ${p.key}`);
    // a city that the coarse coast has put into the water steps onto the nearest land
    const [sx, sy] = project(L.sites[p.key]);
    if (play[Math.floor(sy) * W + Math.floor(sx)] > 0) return [sx, sy];
    let near = null, best = 40;
    for (let y = Math.max(0, Math.floor(sy) - 40); y < Math.min(H, sy + 40); y++) for (let x = Math.max(0, Math.floor(sx) - 40); x < Math.min(W, sx + 40); x++) {
      const d = Math.hypot(x - sx, y - sy);
      if (play[y * W + x] > 5 && d < best) { best = d; near = [x, y]; }
    }
    if (!near) throw new Error(`${name}: ${p.key} is not on playable land`);
    return near;
  });
  // even out province sizes a little without losing the geography
  let sites = start.map((p) => p.slice());
  for (let it = 0; it < L.relax; it++) {
    const acc = sites.map(() => [0, 0, 0]);
    for (let y = 2; y < H; y += 4) {
      for (let x = 2; x < W; x += 4) {
        if (play[y * W + x] <= 0) continue;
        let bi = 0, bd = Infinity;
        for (let i = 0; i < n; i++) {
          const d = (x - sites[i][0]) ** 2 + (y - sites[i][1]) ** 2;
          if (d < bd) { bd = d; bi = i; }
        }
        acc[bi][0] += x; acc[bi][1] += y; acc[bi][2]++;
      }
    }
    sites = sites.map((p, i) => {
      const c = acc[i];
      if (!c[2]) return p;
      const q = [p[0] + 0.55 * (c[0] / c[2] - p[0]) + 0.2 * (start[i][0] - p[0]), p[1] + 0.55 * (c[1] / c[2] - p[1]) + 0.2 * (start[i][1] - p[1])];
      return play[Math.floor(q[1]) * W + Math.floor(q[0])] > 4 ? q : p;
    });
  }
  sites.forEach((p, i) => {
    if (!(play[Math.floor(p[1]) * W + Math.floor(p[0])] > 0)) throw new Error(`${name}: ${provs[i].key} is not on playable land`);
  });
  const owner = growProvinces(sites, play, W, H, L.ox, L.oy);
  const isLand = (k) => land[k] > 0;
  const isProv = (k) => owner[k] >= 0;

  // shared borders: pixel counts per pair and distance of every pixel to the nearest border
  const shared = new Map();
  const pairKey = (i, j) => Math.min(i, j) + ':' + Math.max(i, j);
  const bis = new Float32Array(W * H).fill(1e9);
  const borderPair = new Map();
  for (let y = 0; y < H - 1; y++) {
    for (let x = 0; x < W - 1; x++) {
      const k = y * W + x;
      for (const q of [k + 1, k + W]) {
        if (owner[k] === owner[q] || !isLand(k) || !isLand(q)) continue;
        bis[k] = 0.5; bis[q] = 0.5;
        if (owner[k] < 0 || owner[q] < 0) continue;
        const key = pairKey(owner[k], owner[q]);
        shared.set(key, (shared.get(key) || 0) + 1);
        borderPair.set(k, key); borderPair.set(q, key);
      }
    }
  }
  const nearPair = new Map(borderPair);
  const relax = (k, q, w) => {
    if (bis[q] + w < bis[k]) {
      bis[k] = bis[q] + w;
      if (nearPair.has(q)) nearPair.set(k, nearPair.get(q)); else nearPair.delete(k);
    }
  };
  for (let y = 0; y < H; y++) for (let x = 0; x < W; x++) {
    const k = y * W + x;
    if (x) relax(k, k - 1, 1);
    if (y) { relax(k, k - W, 1); if (x) relax(k, k - W - 1, 1.4142); if (x < W - 1) relax(k, k - W + 1, 1.4142); }
  }
  for (let y = H - 1; y >= 0; y--) for (let x = W - 1; x >= 0; x--) {
    const k = y * W + x;
    if (x < W - 1) relax(k, k + 1, 1);
    if (y < H - 1) { relax(k, k + W, 1); if (x < W - 1) relax(k, k + W + 1, 1.4142); if (x) relax(k, k + W - 1, 1.4142); }
  }
  const areas = new Array(n).fill(0);
  for (let k = 0; k < W * H; k++) if (owner[k] >= 0) areas[owner[k]]++;
  const key2id = new Map(provs.map((p, i) => [p.key, i]));
  const adjacency = provs.map(() => []);
  for (const [key, len] of shared) {
    if (len < 18) continue; // corner contacts are not a road
    const [i, j] = key.split(':').map(Number);
    adjacency[i].push(provs[j].key); adjacency[j].push(provs[i].key);
  }
  const ferries = (L.ferries || []).map((f) => f.map((key) => key2id.get(key)));
  for (const [i, j] of ferries) {
    if (shared.has(pairKey(i, j))) throw new Error(`${name}: a ferry between neighbours ${provs[i].key} and ${provs[j].key}`);
    adjacency[i].push(provs[j].key); adjacency[j].push(provs[i].key);
  }
  const img = new Img(W, H);
  // Green strips along the rivers of hot countries: Nile, Euphrates, Tigris.
  const green = [];
  for (const line of L.rivers || []) {
    for (let i = 0; i + 1 < line.length; i++) {
      if (Math.max(line[i][1], line[i + 1][1]) < 36.5) green.push([...project(line[i]), ...project(line[i + 1])]);
    }
  }
  const oasis = (x, y) => {
    let d = 99;
    for (const [ax, ay, bx, by] of green) {
      if (x < Math.min(ax, bx) - 30 || x > Math.max(ax, bx) + 30 || y < Math.min(ay, by) - 30 || y > Math.max(ay, by) + 30) continue;
      const t = clamp(((x - ax) * (bx - ax) + (y - ay) * (by - ay)) / ((bx - ax) ** 2 + (by - ay) ** 2 || 1), 0, 1);
      d = Math.min(d, Math.hypot(x - ax - (bx - ax) * t, y - ay - (by - ay) * t));
    }
    return d > 40 ? 0 : 1 - smooth(5, 25, d + (fbm(x * 0.06, y * 0.06, 73, 2) - 0.5) * 16);
  };
  // Sea: four depths with soft edges and engraved lines that follow the coast.
  const depths = [hex('#2f6d80'), hex('#1f4f66'), hex('#163b50'), hex('#0f2a3c')];
  const paper0 = hex('#e6d3a6'), paper1 = hex('#c9ae7c');
  const TERRAIN_TINT = { plains: hex('#dcc890'), hills: hex('#cdb07a'), mountains: hex('#b89a6c'), forest: hex('#b9b276') };
  for (let y = 0; y < H; y++) {
    for (let x = 0; x < W; x++) {
      const k = y * W + x, i = k * 4;
      const n1 = fbm(x * 0.012, y * 0.012, 3, 5);
      const grain = fbm(x * 0.35, y * 0.35, 6, 2) - 0.5;
      let c;
      if (isLand(k)) {
        const ter = isProv(k) ? TERRAIN_TINT[provs[owner[k]].terrain] || paper0 : hex('#b8a279');
        c = mix(mix(paper0, paper1, n1), ter, 0.6);
        // the climate: damp green meadows in the north, bleached grass by the warm sea, a yellow steppe in the east
        const [lon, lat] = degrees(x, y);
        const damp = smooth(41.5, 49, lat + (fbm(x * 0.009, y * 0.009, 71, 3) - 0.5) * 6), steppe = damp * smooth(27, 36, lon);
        c = mix(c, hex('#a9b06c'), damp * (1 - steppe) * 0.42);
        c = mix(c, hex('#d3bb6a'), steppe * 0.4);
        c = mix(c, hex('#c9c6b4'), smooth(52.5, 57, lat) * 0.45);
        if (L.desert) c = mix(c, hex('#e6c583'), sand(x, y) * 0.75);
        c = mix(c, hex('#8fa257'), oasis(x, y) * 0.62);
        // the coast is lighter, valleys are shaded
        c = mix(c, hex('#f2e4bd'), (1 - smooth(0, 9, land[k])) * 0.4);
        c = mix(c, hex('#8d7350'), smooth(0.52, 0.75, fbm(x * 0.03, y * 0.03, 12, 4)) * 0.28);
        c = c.map((v) => clamp(v + grain * 16, 0, 255));
      } else {
        const d = -land[k] + (fbm(x * 0.02, y * 0.02, 41, 4) - 0.5) * 34;
        c = mix(depths[0], depths[1], smooth(2, 16, d));
        c = mix(c, depths[2], smooth(26, 46, d));
        c = mix(c, depths[3], smooth(78, 120, d));
        c = c.map((v) => clamp(v + grain * 7, 0, 255));
      }
      img.d[i] = c[0]; img.d[i + 1] = c[1]; img.d[i + 2] = c[2]; img.d[i + 3] = 1;
    }
  }
  img.paint((x, y) => {
    const k = Math.floor(y) * W + Math.floor(x);
    if (land[k] > 0) return 0;
    const d = -land[k];
    let a = 0;
    for (const [at, w, strength] of [[5, 0.9, 0.55], [11, 0.8, 0.38], [18, 0.7, 0.26], [27, 0.7, 0.17], [38, 0.7, 0.1]]) a = Math.max(a, clamp(w + 0.4 - Math.abs(d - at), 0, 1) * strength);
    return a;
  }, [176, 214, 214]);
  img.paint((x, y) => {
    const k = Math.floor(y) * W + Math.floor(x);
    return clamp(1.9 - Math.abs(land[k] - 0.4) / 1.0, 0, 1);
  }, hex('#1c120a'));

  // Rivers: a dark bank and light water, thicker towards the mouth.
  for (const line of L.rivers || []) {
    const pts = [];
    const P0 = line.map(project);
    for (let i = 0; i + 1 < P0.length; i++) {
      for (let t = 0; t < 1; t += 0.08) {
        const x = P0[i][0] + (P0[i + 1][0] - P0[i][0]) * t, y = P0[i][1] + (P0[i + 1][1] - P0[i][1]) * t;
        pts.push([x + (fbm(x * 0.06, y * 0.06, 51, 3) - 0.5) * 16, y + (fbm(x * 0.06, y * 0.06, 52, 3) - 0.5) * 16]);
      }
    }
    for (const [extra, col] of [[2.2, '#3a2a1a'], [0, '#5f9db0']]) {
      for (let i = 0; i + 1 < pts.length; i++) {
        const [ax, ay] = pts[i], [bx, by] = pts[i + 1];
        const w = 1.2 + (1.6 * i) / pts.length + extra;
        const sd = cov1(S.line(ax, ay, bx, by, w));
        img.paint((x, y) => (land[Math.floor(y) * W + Math.floor(x)] > 0 ? sd(x, y) : 0), hex(col), extra ? 0.7 : 1, Math.min(ax, bx) - 4, Math.min(ay, by) - 4, Math.max(ax, bx) + 4, Math.max(ay, by) + 4);
      }
    }
  }
  // relief decorations (seeded, kept away from province centres and borders)
  const dec = rng(4242 + n);
  const centroids = provs.map(() => [0, 0, 0]);
  const boxes = provs.map(() => [W, H, 0, 0]);
  for (let k = 0; k < W * H; k++) {
    if (!isProv(k)) continue;
    const c = centroids[owner[k]], b = boxes[owner[k]], x = k % W, y = Math.floor(k / W);
    c[0] += x; c[1] += y; c[2] += 1;
    b[0] = Math.min(b[0], x); b[1] = Math.min(b[1], y); b[2] = Math.max(b[2], x); b[3] = Math.max(b[3], y);
  }
  // label anchor: deep inside the province, close to its centroid
  const centers = centroids.map((c, i) => {
    const gx = c[0] / c[2], gy = c[1] / c[2];
    let best = -Infinity, at = sites[i];
    for (let y = boxes[i][1]; y <= boxes[i][3]; y += 2) {
      for (let x = boxes[i][0]; x <= boxes[i][2]; x += 2) {
        const k = y * W + x;
        if (owner[k] !== i) continue;
        const v = Math.min(bis[k], land[k], 34) - 0.45 * Math.hypot(x - gx, y - gy);
        if (v > best) { best = v; at = [x, y]; }
      }
    }
    const [nx, ny] = (L.nudge && L.nudge[provs[i].key]) || [0, 0];
    return [at[0] + nx, at[1] + ny];
  });
  // One mountain of an engraved range: a broken ridge line, a lit and a hatched slope, soft foot.
  const peak = (x, y, s) => {
    const j = (k) => (hash2(Math.floor(x * 7), Math.floor(y * 7), k) - 0.5) * s;
    const box = [x - s * 1.7, y - s * 1.3, x + s * 1.9, y + s];
    const apex = [x + j(1) * 0.3, y - s];
    const left = [[x - s * 1.45, y + s * 0.62], [x - s * 0.95 + j(2) * 0.2, y + s * 0.05], [x - s * 0.6, y - s * 0.12 + j(3) * 0.25], [x - s * 0.28, y - s * 0.62 + j(4) * 0.2], apex];
    const right = [apex, [x + s * 0.3, y - s * 0.48 + j(5) * 0.2], [x + s * 0.62, y - s * 0.3 + j(6) * 0.2], [x + s * 1.05 + j(7) * 0.2, y + s * 0.2], [x + s * 1.6, y + s * 0.62]];
    const spine = [apex, [x + j(8) * 0.5, y - s * 0.35], [x - s * 0.1 + j(9) * 0.5, y + s * 0.1], [x + s * 0.12, y + s * 0.62]];
    const foot = (yy) => 1 - smooth(y + s * 0.25, y + s * 0.62, yy); // fades into the ground
    const lit = cov1(S.poly([...left, ...spine.slice(1)])), shade = cov1(S.poly([...right, ...spine.slice(1).reverse()]));
    img.paint((px, py) => lit(px, py) * foot(py), hex('#d9bf8c'), 0.95, ...box);
    img.paint((px, py) => shade(px, py) * foot(py), hex('#8a6c48'), 0.95, ...box);
    const stroke = (pts, w, a) => {
      for (let i = 0; i + 1 < pts.length; i++) {
        const sd = cov1(S.line(pts[i][0], pts[i][1], pts[i + 1][0], pts[i + 1][1], w));
        img.paint((px, py) => sd(px, py) * (0.25 + 0.75 * foot(py)), hex('#2f2012'), a, Math.min(pts[i][0], pts[i + 1][0]) - 2, Math.min(pts[i][1], pts[i + 1][1]) - 2, Math.max(pts[i][0], pts[i + 1][0]) + 2, Math.max(pts[i][1], pts[i + 1][1]) + 2);
      }
    };
    // eternal snow on the high ones, the lower the farther north
    const [, lat] = degrees(x, y);
    const cap = clamp((s - lerpKnots([[34, 17], [40, 12.5], [47, 9], [56, 7]], lat)) / 3.5, 0, 1);
    if (cap > 0) {
      const edge = (px) => y - s + s * (0.34 + 0.34 * cap) + Math.sin(px * 1.7 + x) * s * 0.1;
      img.paint((px, py) => lit(px, py) * clamp(edge(px) - py + 0.5, 0, 1), hex('#fbfaf4'), 0.96, ...box);
      img.paint((px, py) => shade(px, py) * clamp(edge(px) - py + 0.5, 0, 1), hex('#b9c6d2'), 0.96, ...box);
    }
    stroke(left, 1.1, 0.8);
    stroke(right, 1.5, 0.95);
    stroke(spine, 0.9, 0.6);
    const hatch = Math.max(3, Math.round(s / 2.6));
    for (let i = 1; i <= hatch; i++) {
      const t = i / (hatch + 1);
      const at = right[Math.min(right.length - 1, Math.floor(t * (right.length - 1)))], next = right[Math.min(right.length - 1, Math.floor(t * (right.length - 1)) + 1)];
      const u = t * (right.length - 1) - Math.floor(t * (right.length - 1));
      const hx = at[0] + (next[0] - at[0]) * u, hy = at[1] + (next[1] - at[1]) * u;
      stroke([[hx, hy], [hx - s * 0.22, hy + s * (0.5 - t * 0.2)]], 0.8, 0.55);
    }
  };
  const tree = (x, y, s) => {
    const box = [x - s - 2, y - s * 2.2, x + s + 2, y + s + 2];
    img.paint(cov1(S.rect(x, y + s * 0.6, 0.8, s * 0.5)), hex('#3a2817'), 0.9, ...box);
    for (const [dy, w] of [[0.35, 1], [-0.35, 0.78], [-1, 0.52]]) {
      const tri = S.poly([[x - s * w, y + s * (dy + 0.35)], [x, y + s * (dy - 0.75)], [x + s * w, y + s * (dy + 0.35)]]);
      img.paint(cov1((px, py) => tri(px, py) - 0.7), hex('#1f2a14'), 0.9, ...box);
      img.paint(cov1(tri), (px) => (px < x ? hex('#6b7d3c') : hex('#45572a')), 1, ...box);
    }
  };
  // a dune: a crest with a shaded lee
  const dune = (x, y, s) => {
    const box = [x - s * 1.5, y - s, x + s * 1.5, y + s];
    const top = (px) => y - s * 0.5 * Math.cos(((px - x) / s) * 1.25);
    const body = (px, py) => (Math.abs(px - x) > s * 1.25 ? 0 : clamp(py - top(px) + 0.5, 0, 1) * (1 - smooth(0, s * 0.5, py - top(px))));
    img.paint(body, hex('#b98a4c'), 0.55, ...box);
    img.paint((px, py) => (Math.abs(px - x) > s * 1.25 ? 0 : clamp(1.1 - Math.abs(py - top(px)), 0, 1)), hex('#7a5528'), 0.6, ...box);
  };
  // a leafy tree of the temperate lands, a slim cypress of the warm coasts, a palm, tufts of the steppe
  const leafy = (x, y, s) => {
    const box = [x - s * 1.4 - 2, y - s * 1.8, x + s * 1.4 + 2, y + s + 2];
    img.paint(cov1(S.rect(x, y + s * 0.6, 0.8, s * 0.5)), hex('#3a2817'), 0.9, ...box);
    const crown = S.union(S.circle(x - s * 0.42, y - s * 0.15, s * 0.58), S.circle(x + s * 0.42, y - s * 0.1, s * 0.56), S.circle(x, y - s * 0.68, s * 0.62));
    img.paint(cov1((px, py) => crown(px, py) - 0.7), hex('#1f2a14'), 0.9, ...box);
    img.paint(cov1(crown), (px, py) => mix(hex('#8d9d4c'), hex('#4c6130'), smooth(-0.7, 0.8, (px - x + (py - y)) / s)), 1, ...box);
  };
  const cypress = (x, y, s) => {
    const box = [x - s - 2, y - s * 2.4, x + s + 2, y + s + 2];
    img.paint(cov1(S.rect(x, y + s * 0.7, 0.7, s * 0.4)), hex('#3a2817'), 0.9, ...box);
    const body = S.ellipse(x, y - s * 0.6, s * 0.4, s * 1.25);
    img.paint(cov1((px, py) => body(px, py) - 0.7), hex('#1f2a14'), 0.9, ...box);
    img.paint(cov1(body), (px) => (px < x ? hex('#5f7440') : hex('#3b5230')), 1, ...box);
  };
  const palm = (x, y, s) => {
    const box = [x - s * 1.6 - 2, y - s * 2.2, x + s * 1.6 + 2, y + s + 2];
    const top = [x + s * 0.2, y - s * 1.1];
    img.paint(cov1(S.line(x, y + s * 0.9, top[0], top[1], 1.5)), hex('#5a3d1f'), 1, ...box);
    for (const [dx, dy] of [[-1.15, 0.1], [-0.85, -0.6], [0, -0.95], [0.85, -0.6], [1.15, 0.1]]) {
      const mid = [top[0] + dx * s * 0.6, top[1] + dy * s * 0.7 - s * 0.16], tip = [top[0] + dx * s, top[1] + dy * s * 0.7 + s * 0.24];
      for (const [w, col] of [[2.5, '#1f2a14'], [1.4, '#6f8a3c']]) {
        img.paint(cov1(S.line(...top, ...mid, w)), hex(col), 1, ...box);
        img.paint(cov1(S.line(...mid, ...tip, w * 0.8)), hex(col), 1, ...box);
      }
    }
  };
  const grass = (x, y, s) => {
    for (const d of [-0.55, 0, 0.55]) img.paint(cov1(S.line(x + d * s * 0.6, y + s * 0.4, x + d * s * 1.3, y - s * (0.55 - Math.abs(d) * 0.3), 0.9)), hex('#7c6b30'), 0.75, x - s * 1.4, y - s, x + s * 1.4, y + s);
  };
  // What grows here: by the climate, a little mixed.
  const plant = (x, y) => {
    const [lon, lat] = degrees(x, y), r = dec();
    if (sand(x, y) > 0.35 || lat < 33 || oasis(x, y) > 0.4) return 'palm';
    if (lat < 41.8) return r < 0.5 ? 'cypress' : r < 0.85 ? 'leafy' : 'tree';
    if (lon > 31 && r < 0.55) return 'grass';
    return lat > 50.5 ? (r < 0.72 ? 'tree' : 'leafy') : r < 0.62 ? 'leafy' : 'tree';
  };
  const linked = new Set();
  provs.forEach((p, i) => (p.neighbors || []).forEach((nb) => key2id.has(nb) && linked.add(pairKey(i, key2id.get(nb)))));
  // Land outside the scenario: ranges where the ground rises (bands of noise), woods between them;
  // closed borders of the short campaign are walls of mountains.
  const relief = []; // painted together from north to south
  {
    const spots = [];
    for (let tries = 0; tries < 16000; tries++) {
      const x = dec() * W, y = dec() * H, k = Math.floor(y) * W + Math.floor(x);
      const closed = bis[k] < 3 && nearPair.has(k) && shared.get(nearPair.get(k)) >= 18 && !linked.has(nearPair.get(k));
      const outside = isLand(k) && !isProv(k) && land[k] > 13 && bis[k] > 12;
      if (!closed && !outside) continue;
      // far lands of the big map: a few ranges, not a field of peaks
      const high = Math.abs(fbm(x * 0.0085, y * 0.0085, 91, 3) - 0.5) < (L.desert ? 0.026 : 0.075);
      const sandy = !high && sand(x, y) > 0.5;
      const wood = !high && !sandy && fbm(x * 0.016, y * 0.016, 92, 3) > 0.56;
      if (sandy) {
        if (fbm(x * 0.012, y * 0.02, 94, 3) < 0.5 || spots.some((q) => Math.hypot(q[0] - x, (q[1] - y) * 2.2) < 25)) continue;
        spots.push([x, y]);
        relief.push(['dune', x, y, 8 + dec() * 5]);
        continue;
      }
      if (!closed && !high && !wood) continue;
      if (spots.some((q) => Math.hypot(q[0] - x, (q[1] - y) * 1.5) < (closed ? 14 : high ? 21 : 9))) continue;
      spots.push([x, y]);
      relief.push(closed || high ? ['peak', x, y, closed ? 10 : 11 + dec() * 7] : [plant(x, y), x, y, 4 + dec() * 1.6]);
    }
  }
  for (let i = 0; i < n; i++) {
    const t = provs[i].terrain;
    const mountainous = t === 'mountains', hilly = t === 'hills', woody = t === 'forest';
    const size = clamp(areas[i] / 6500, 0.6, 2.4);
    const want = Math.round((mountainous ? 13 : hilly ? 8 : woody ? 26 : 5) * size);
    const bx = boxes[i];
    const near = [];
    // ranges run along one line through the province, woods gather in groves
    const lean = -0.55 + dec() * 0.5, gx = centers[i][0] + (dec() - 0.5) * 30, gy = centers[i][1] + (dec() - 0.5) * 20;
    for (let tries = 0; tries < 900 && near.length < want; tries++) {
      const x = bx[0] + dec() * (bx[2] - bx[0]), y = bx[1] + dec() * (bx[3] - bx[1]);
      if (x < 8 || y < 10 || x >= W - 8 || y >= H - 8) continue;
      const k = Math.floor(y) * W + Math.floor(x);
      if (owner[k] !== i || land[k] < 12 || bis[k] < 9) continue;
      const dx = Math.abs(x - centers[i][0]), dy = y - centers[i][1];
      if (dx < 46 * L.ui && dy > -34 * L.ui && dy < 40 * L.ui) continue; // room for the name and the standards
      const rock = mountainous || hilly;
      if (rock && Math.abs(y - gy + (x - gx) * lean) > (mountainous ? 34 : 24) * size && dec() < 0.8) continue;
      if (!rock && fbm(x * 0.03, y * 0.03, 93, 3) < (woody ? 0.44 : 0.52)) continue;
      const gap = mountainous ? 14 : hilly ? 14 : 8;
      if (near.some((q) => Math.hypot(q[0] - x, (q[1] - y) * 1.6) < gap)) continue;
      near.push([x, y]);
      if (!rock && sand(x, y) > 0.5) relief.push(['dune', x, y, 6 + dec() * 3]);
      else relief.push(mountainous ? ['peak', x, y, 9 + dec() * 5] : hilly ? ['peak', x, y, 6 + dec() * 2.5] : [woody && !(sand(x, y) > 0.35) ? (dec() < 0.55 ? plant(x, y).replace('grass', 'leafy') : 'tree') : plant(x, y), x, y, 3.6 + dec() * 1.4]);
    }
  }
  relief.sort((p, q) => p[2] - q[2]);

  // roads between neighbours (dashed), drawn before borders
  const edges = [];
  for (let i = 0; i < n; i++) {
    for (const nb of provs[i].neighbors || []) {
      const j = key2id.get(nb);
      if (j === undefined || j < i || ferries.some((f) => f.includes(i) && f.includes(j))) continue;
      edges.push([i, j]);
    }
  }
  // Roads wind a little; with (nearly) every border open only the shortest net of them is drawn.
  const closed = [...shared].filter(([key, len]) => len >= 18 && !linked.has(key)).length;
  const allOpen = closed <= shared.size * 0.1;
  let net = edges;
  if (allOpen) {
    const parent = provs.map((_, i) => i);
    const root = (i) => (parent[i] === i ? i : (parent[i] = root(parent[i])));
    const dist = ([i, j]) => Math.hypot(centers[i][0] - centers[j][0], centers[i][1] - centers[j][1]);
    net = edges.slice().sort((p, q) => dist(p) - dist(q)).filter(([i, j]) => {
      const a = root(i), b = root(j);
      if (a === b) return false;
      parent[a] = b;
      return true;
    });
  }
  for (const [i, j] of net) {
    const [ax, ay] = centers[i], [bx2, by2] = centers[j];
    const len = Math.hypot(bx2 - ax, by2 - ay), nx = -(by2 - ay) / len, ny = (bx2 - ax) / len;
    const pts = [];
    for (let t = 0; t <= 1.0001; t += 6 / len) {
      const bend = (fbm(i * 3.1 + t * 3, j * 1.7, 61, 3) - 0.5) * 34 * Math.sin(Math.PI * t);
      pts.push([ax + (bx2 - ax) * t + nx * bend, ay + (by2 - ay) * t + ny * bend]);
    }
    for (const [w, col, a] of [[3.6, '#4a3420', 0.55], [1.9, '#f1dcae', 0.95]]) {
      for (let k = 0; k + 1 < pts.length; k++) {
        const [px, py] = pts[k], [qx, qy] = pts[k + 1];
        const sd = cov1(S.line(px, py, qx, qy, w));
        img.paint((x, y) => (land[Math.floor(y) * W + Math.floor(x)] > 1 ? sd(x, y) : 0), hex(col), a, Math.min(px, qx) - 3, Math.min(py, qy) - 3, Math.max(px, qx) + 3, Math.max(py, qy) + 3);
      }
    }
  }
  // crossings: a dashed line over the water
  for (const [i, j] of ferries) {
    const [ax, ay] = centers[i], [bx2, by2] = centers[j];
    const len = Math.hypot(bx2 - ax, by2 - ay);
    for (let t = 0; t < len; t += 9) {
      const [px, py, qx, qy] = [t, t + 4.5].flatMap((d) => [ax + ((bx2 - ax) * d) / len, ay + ((by2 - ay) * d) / len]);
      const sd = cov1(S.line(px, py, qx, qy, 1.8));
      img.paint((x, y) => (land[Math.floor(y) * W + Math.floor(x)] > -1 ? 0 : sd(x, y)), hex('#f1dcae'), 0.85, Math.min(px, qx) - 3, Math.min(py, qy) - 3, Math.max(px, qx) + 3, Math.max(py, qy) + 3);
    }
  }
  for (const [kind, x, y, size] of relief) ({ peak, tree, dune, leafy, cypress, palm, grass })[kind](x, y, size);
  // short strokes of waves on the open sea
  for (let tries = 0, set = []; tries < W * H / 900; tries++) {
    const x = 20 + dec() * (W - 40), y = 20 + dec() * (H - 40), at = (dx) => land[Math.floor(y) * W + clamp(Math.floor(x + dx), 0, W - 1)];
    if (at(-10) > -44 || at(0) > -44 || at(10) > -44 || set.some((q) => Math.hypot(q[0] - x, (q[1] - y) * 1.6) < 52)) continue;
    set.push([x, y]);
    const wave = (px) => y - 2.3 * Math.abs(Math.sin(((px - x) / 8) * Math.PI * 0.5));
    img.paint((px, py) => clamp(1.15 - Math.abs(py - wave(px)), 0, 1) * (1 - smooth(5, 9, Math.abs(px - x))), [150, 200, 208], 0.34, x - 10, y - 5, x + 10, y + 4);
  }

  // province borders (dark) and rivers along shared borders
  const riverPairs = new Set();
  for (const e of scenario.river_edges || []) {
    const a = key2id.get(e[0]), b = key2id.get(e[1]);
    if (a !== undefined && b !== undefined) riverPairs.add(Math.min(a, b) + ':' + Math.max(a, b));
  }
  img.paint((x, y) => {
    const k = Math.floor(y) * W + Math.floor(x);
    if (!isLand(k) || bis[k] > 3) return 0;
    return clamp(1.7 - bis[k], 0, 1) * smooth(0, 3, land[k]);
  }, hex('#2c1d10'), 0.8);
  if (riverPairs.size) {
    img.paint((x, y) => {
      const k = Math.floor(y) * W + Math.floor(x);
      if (!isProv(k) || bis[k] > 4 || !riverPairs.has(nearPair.get(k))) return 0;
      return clamp(3.6 - bis[k], 0, 1);
    }, hex('#3f7fb0'), 1);
  }
  // Compass rose on the western sea.
  {
    const [cx, cy] = L.compass || [205, H - 150];
    const gold = hex('#d9b36c');
    img.paint(cov1(S.ring(cx, cy, 30, 1.2)), gold, 0.8, cx - 60, cy - 60, cx + 60, cy + 60);
    img.paint(cov1(S.ring(cx, cy, 12, 1.2)), gold, 0.8, cx - 60, cy - 60, cx + 60, cy + 60);
    for (let k = 0; k < 8; k++) {
      const a = (k * Math.PI) / 4, len = k % 2 ? 28 : 46, w = k % 2 ? 4 : 6;
      const tip = [cx + Math.sin(a) * len, cy - Math.cos(a) * len];
      for (const side of [-1, 1]) {
        const base = [cx + Math.sin(a + side * 0.785) * w, cy - Math.cos(a + side * 0.785) * w];
        img.paint(cov1(S.poly([[cx, cy], tip, base])), side < 0 ? hex('#f0d08c') : hex('#6b4a22'), 0.95, cx - 60, cy - 60, cx + 60, cy + 60);
      }
    }
  }
  // vignette
  img.paint((x, y) => {
    const dx = Math.abs(x - W / 2) / (W / 2), dy = Math.abs(y - H / 2) / (H / 2);
    return smooth(0.78, 1.1, Math.pow(dx ** 4 + dy ** 4, 0.25)) * 0.42;
  }, [6, 10, 14]);

  // province masks: white, inset from the borders, half resolution (stretched ×2 at runtime)
  const masks = [];
  for (let i = 0; i < n; i++) {
    let [x0, y0, x1, y1] = boxes[i];
    if (x1 <= x0) throw new Error(`${name}: ${provs[i].key} got no land`);
    x0 = Math.max(0, x0 - 2) & ~1; y0 = Math.max(0, y0 - 2) & ~1;
    x1 = Math.min(W, x1 + 3); y1 = Math.min(H, y1 + 3);
    const mw = Math.ceil((x1 - x0) / 2), mh = Math.ceil((y1 - y0) / 2);
    const m = new Img(mw, mh);
    for (let my = 0; my < mh; my++) {
      for (let mx = 0; mx < mw; mx++) {
        let a = 0;
        for (let sy = 0; sy < 2; sy++) {
          for (let sx = 0; sx < 2; sx++) {
            const x = x0 + mx * 2 + sx, y = y0 + my * 2 + sy;
            if (x >= W || y >= H) continue;
            const k = y * W + x;
            if (owner[k] !== i) continue;
            a += smooth(1.5, 5, bis[k]) * smooth(0, 4, land[k]);
          }
        }
        const j = (my * mw + mx) * 4;
        m.d[j] = 255; m.d[j + 1] = 255; m.d[j + 2] = 255; m.d[j + 3] = a / 4;
      }
    }
    masks.push({ img: m, x: x0, y: y0, w: mw * 2, h: mh * 2 });
  }
  // `inside` is looked for within the box
  const halfMask = (box, inside, coverage) => {
    let x0 = W, y0 = H, x1 = -1, y1 = -1;
    for (let y = box[1]; y <= box[3]; y++) for (let x = box[0]; x <= box[2]; x++) {
      if (!inside(y * W + x)) continue;
      x0 = Math.min(x0, x); y0 = Math.min(y0, y); x1 = Math.max(x1, x); y1 = Math.max(y1, y);
    }
    if (x1 < 0) return null;
    x0 = Math.max(0, x0 - 2) & ~1; y0 = Math.max(0, y0 - 2) & ~1;
    const mw = Math.ceil((Math.min(W, x1 + 3) - x0) / 2), mh = Math.ceil((Math.min(H, y1 + 3) - y0) / 2);
    const m = new Img(mw, mh);
    for (let my = 0; my < mh; my++) {
      for (let mx = 0; mx < mw; mx++) {
        let a = 0;
        for (let q = 0; q < 4; q++) {
          const x = x0 + mx * 2 + (q & 1), y = y0 + my * 2 + (q >> 1);
          if (x < W && y < H && inside(y * W + x)) a += coverage(y * W + x);
        }
        m.d.set([255, 255, 255, a / 4], (my * mw + mx) * 4);
      }
    }
    return { img: m, x: x0, y: y0, w: mw * 2, h: mh * 2 };
  };
  const borders = [];
  for (const key of [...shared.keys()].sort()) {
    const m = halfMask(boxes[key.split(':')[0]].map((v, i) => clamp(v + (i < 2 ? -8 : 8), 0, i % 2 ? H - 1 : W - 1)), (k) => bis[k] < 4 && isProv(k) && nearPair.get(k) === key, (k) => clamp(3.4 - bis[k], 0, 1));
    if (m) borders.push({ ...m, pair: key.split(':').map((v) => Number(v) + 1) });
  }
  const outlines = provs.map((_, i) => halfMask(boxes[i], (k) => owner[k] === i && Math.min(bis[k], land[k]) < 6, (k) => clamp(5 - Math.min(bis[k], land[k]), 0, 1)));

  // coarse ownership grid for picking: one character per cell, '.' = nobody, 'A' = province 1
  // winter: snow over the land, deeper in the north, on high ground and around the peaks
  const high = new Float32Array((W >> 1) * (H >> 1));
  for (const [kind, px, py, size] of relief) {
    if (kind !== 'peak') continue;
    const r = size * 2.6;
    for (let y = Math.max(0, (py - r) >> 1); y < Math.min(H >> 1, (py + r) / 2); y++) for (let x = Math.max(0, (px - r) >> 1); x < Math.min(W >> 1, (px + r) / 2); x++) {
      const j = y * (W >> 1) + x;
      high[j] = Math.max(high[j], 1 - Math.hypot(x * 2 - px, y * 2 - py + size * 0.4) / r);
    }
  }
  const snow = new Img(W >> 1, H >> 1).fill((x, y) => {
    const k = Math.floor(y) * 2 * W + Math.floor(x) * 2;
    const deep = fbm(x * 0.05, y * 0.05, 63, 4) * 0.7 + (1 - (y * 2) / H) * 0.32 + high[Math.floor(y) * (W >> 1) + Math.floor(x)] * 0.55;
    // Snow lies where winters are cold: north of the line, and in the mountains wherever they are. The warm sea keeps the coast bare.
    const [lon, lat] = degrees(x * 2, y * 2), up = high[Math.floor(y) * (W >> 1) + Math.floor(x)];
    const [from, to] = L.snowLine;
    const land_cold = smooth(from, to, lat + clamp((lon - 14) * 0.12, 0, 2.5) + (fbm(x * 0.03, y * 0.03, 64, 3) - 0.5) * 2.4) * (0.45 + 0.55 * smooth(4, 60, land[k]));
    const alpine = smooth(0.25, 0.75, up) * smooth(from - 9, from - 3, lat);
    return [244, 248, 252, smooth(0, 7, land[k]) * Math.max(land_cold * (0.2 + 0.58 * smooth(0.36, 0.85, deep)), alpine * 0.8)];
  });
  // provinces where a battle in winter is fought on snow
  const snowy = provs.map((p, i) => {
    const [x0, y0, x1, y1] = boxes[i];
    let sum = 0, count = 0;
    for (let y = y0; y <= y1; y += 4) for (let x = x0; x <= x1; x += 4) {
      if (owner[y * W + x] !== i) continue;
      sum += snow.d[((y >> 1) * (W >> 1) + (x >> 1)) * 4 + 3] || 0;
      count += 1;
    }
    return count > 0 && sum / count > 0.27;
  });
  // sea lanes of the ships: always clear of the coast
  const lanes = (L.lanes || []).map((lane) => {
    lane.forEach((p, i) => {
      const q = lane[(i + 1) % lane.length];
      for (let t = 0; t < 1; t += 0.05) {
        const x = Math.round(p[0] + (q[0] - p[0]) * t), y = Math.round(p[1] + (q[1] - p[1]) * t);
        if (!(land[y * W + x] < -14)) throw new Error(`${name}: a sea lane runs aground at ${x},${y}`);
      }
    });
    return lane;
  });

  // More provinces than letters: the number itself, two or three digits a cell.
  const PICK = 6;
  const digits = n <= 52 ? 0 : String(n).length;
  if (digits && n > 200) throw new Error(`${name}: too many provinces for the pick grid`);
  const pick = [];
  for (let gy = 0; gy < Math.ceil(H / PICK); gy++) {
    let row = '';
    for (let gx = 0; gx < Math.ceil(W / PICK); gx++) {
      const votes = new Map();
      for (let y = gy * PICK; y < Math.min(H, (gy + 1) * PICK); y++) {
        for (let x = gx * PICK; x < Math.min(W, (gx + 1) * PICK); x++) {
          const o = owner[y * W + x];
          if (o >= 0) votes.set(o, (votes.get(o) || 0) + 1);
        }
      }
      const top = [...votes].sort((p, q) => q[1] - p[1])[0];
      row += !top ? '.'.repeat(digits || 1) : digits ? String(top[0] + 1).padStart(digits, '0') : String.fromCharCode(65 + top[0] + (top[0] >= 26 ? 6 : 0));
    }
    pick.push(row);
  }
  const layout = {
    map_version: 3,
    scenario: name,
    width: W,
    height: H,
    ui_scale: L.ui,
    provinces: provs.map((p, i) => ({
      id: i + 1,
      key: p.key,
      center: [Math.round(centers[i][0]), Math.round(centers[i][1])],
      ...(snowy[i] ? { snow: true } : {}),
      mask: { image: `${name}_p${i + 1}`, x: masks[i].x, y: masks[i].y, w: masks[i].w, h: masks[i].h },
    })),
    borders: borders.map((b) => ({ a: b.pair[0], b: b.pair[1], image: `${name}_b${b.pair[0]}_${b.pair[1]}`, x: b.x, y: b.y, w: b.w, h: b.h })),
    snow: `${name}_snow`,
    lanes,
    waters: L.waters || [],
    pick: { cell: PICK, ...(digits ? { digits } : {}), rows: pick },
  };
  layout.provinces.forEach((p, i) => {
    const o = outlines[i];
    p.outline = { image: `${name}_o${i + 1}`, x: o.x, y: o.y, w: o.w, h: o.h };
  });
  return { img, snow, masks, borders, outlines, layout, adjacency, areas };
}

// ------------------------------------------------------------------ battle art
const FIELD_W = 880, FIELD_H = 587;
// A drawn field: pale green cloth, darker folds, thin contour lines of the hills, groves at the edges.
// Battlefields by the terrain of the province, each also under snow. The ground is drawn from above;
// everything that catches the eye keeps to the edges, the middle stays clear for the fight.
const FIELDS = {
  meadow: { lo: '#a9b89f', hi: '#b9c5ae', patch: '#97a78d', seed: 13, lines: 0.75, relief: 0, trees: 'groves' },
  plains: { lo: '#b5bd8a', hi: '#cbcf9d', patch: '#a2b179', seed: 41, lines: 0.25, relief: 0, trees: 'few', plots: true, road: true },
  forest: { lo: '#83996f', hi: '#97aa80', patch: '#6d855c', seed: 57, lines: 0.2, relief: 0.4, trees: 'dense' },
  hills: { lo: '#b0ab7c', hi: '#cdc394', patch: '#979a68', seed: 71, lines: 0.9, relief: 1.1, trees: 'few', rocks: 14 },
  mountains: { lo: '#a79c88', hi: '#c4baa6', patch: '#8d8270', seed: 83, lines: 0.35, relief: 1.5, trees: 'pines', rocks: 46, peaks: true },
  coast: { lo: '#b9bd8f', hi: '#cccb9f', patch: '#a4b07f', seed: 97, lines: 0.3, relief: 0.4, trees: 'few', sea: true },
};
function battleField(kind, winter) {
  const F = FIELDS[kind];
  const w = FIELD_W, h = FIELD_H, r = rng(F.seed * 7);
  const snow = (c, k) => (winter ? mix(c, [208, 217, 223], k) : c);
  const height = (x, y) => fbm(x * 0.0042, y * 0.0056, F.seed, 4);
  const H = new Float32Array((w + 2) * (h + 2));
  for (let y = 0; y < h + 2; y++) for (let x = 0; x < w + 2; x++) H[y * (w + 2) + x] = height(x, y);
  const hat = (x, y) => H[Math.floor(y) * (w + 2) + Math.floor(x)];
  const edgeAt = (x, y) => Math.max(Math.abs(x - w / 2) / (w / 2), Math.abs(y - h / 2) / (h / 2));
  const lo = snow(hex(F.lo), 0.72), hi = snow(hex(F.hi), 0.86), patch = snow(hex(F.patch), 0.6);
  const img = new Img(w, h).fill((x, y) => {
    const e = hat(x, y);
    let c = mix(lo, hi, smooth(0.35, 0.65, e));
    const p = fbm(x * 0.007, y * 0.012, F.seed + 4, 3);
    c = mix(c, patch, 0.55 * smooth(0.55, 0.57, p));
    // light from the north-west
    const slope = (hat(x + 1, y) - e + (hat(x, y + 1) - e)) * F.relief * 26;
    const grain = (fbm(x * 0.5, y * 0.5, 19, 2) - 0.5) * 12;
    return c.map((v) => clamp(v * (1 + clamp(slope, -0.13, 0.13)) + grain, 0, 255));
  });
  // farmland: striped plots along the edges
  if (F.plots) {
    const crops = ['#d9c274', '#a98c5e', '#93a862', '#cdb36a', '#b39a68', '#a3b56c'];
    const plots = [[70, 90, 120, 74, 0.2], [196, 46, 96, 58, 0.2], [w - 84, 84, 128, 84, -0.25], [w - 214, 44, 100, 54, -0.25], [84, h - 74, 136, 84, -0.18],
      [226, h - 38, 110, 50, -0.18], [w - 96, h - 82, 140, 88, 0.16], [w - 250, h - 40, 120, 52, 0.16], [30, h / 2 - 10, 60, 120, 0.05], [w - 26, h / 2 + 8, 56, 130, -0.04]];
    plots.forEach(([cx, cy, pw, ph, a], k) => {
      const ca = Math.cos(a), sa = Math.sin(a), col = snow(hex(crops[k % crops.length]), 0.66);
      const local = (x, y) => [(x - cx) * ca + (y - cy) * sa, (y - cy) * ca - (x - cx) * sa];
      const cov = (x, y) => {
        const [u, v] = local(x, y);
        return clamp(Math.min(pw / 2 - Math.abs(u), ph / 2 - Math.abs(v)) + (fbm(x * 0.08, y * 0.08, 5, 2) - 0.5) * 5, 0, 1);
      };
      const R = Math.hypot(pw, ph) / 2 + 3;
      img.paint(cov, (x, y) => {
        const [u, v] = local(x, y);
        const stripe = Math.sin((k % 2 ? u : v) * 0.95) * 0.5 + 0.5;
        const rim = Math.min(pw / 2 - Math.abs(u), ph / 2 - Math.abs(v));
        return mix(mix(col, [90, 74, 44], stripe * 0.2), snow([104, 120, 74], 0.4), 1 - smooth(0, 3.5, rim));
      }, 0.85, cx - R, cy - R, cx + R, cy + R);
    });
  }
  if (F.road) {
    const mid = (x) => h * 0.5 + Math.sin(x * 0.006 + 1) * 46 + (fbm(x * 0.012, 3, 9, 3) - 0.5) * 60;
    img.paint((x, y) => clamp(6.5 - Math.abs(y - mid(x)), 0, 1) * (0.7 + 0.3 * fbm(x * 0.1, y * 0.1, 6, 2)), snow(hex('#c9b286'), 0.4), 0.55);
    img.paint((x, y) => clamp(1.4 - Math.abs(Math.abs(y - mid(x)) - 2.6), 0, 1), snow(hex('#8f7a52'), 0.35), 0.35);
  }
  // contour lines
  const full = F.lines > 0.8;
  img.paint((x, y) => {
    const edge = edgeAt(x, y);
    if (!full && edge < 0.62) return 0;
    const e = hat(x, y), g = Math.hypot(hat(x + 1, y) - e, hat(x, y + 1) - e) + 1e-6;
    const band = Math.abs(((e * 26) % 1) - 0.5);
    return clamp(1.1 - band / (g * 26), 0, 1) * (full ? 0.3 + 0.7 * smooth(0.5, 0.8, edge) : smooth(0.62, 0.8, edge)) * F.lines;
  }, winter ? [176, 190, 198] : full ? [122, 108, 70] : [236, 240, 226], full && !winter ? 0.6 : 1);
  // the sea along the eastern edge: sand, surf, water
  if (F.sea) {
    const shore = (y) => w - 74 + Math.sin(y * 0.011) * 16 + (fbm(2, y * 0.014, 8, 3) - 0.5) * 70;
    img.paint((x, y) => smooth(-52, -20, x - shore(y)), (x, y) => snow(mix(hex('#e2d2a2'), hex('#cdb884'), fbm(x * 0.2, y * 0.2, 7, 2)), 0.45), 0.95);
    img.paint((x, y) => clamp(x - shore(y), 0, 1), (x, y) => mix(hex('#5fa6bf'), hex('#1f5a80'), smooth(0, 70, x - shore(y))));
    for (const [off, a] of [[1.5, 0.95], [9, 0.5], [19, 0.3]]) img.paint((x, y) => clamp(1.6 - Math.abs(x - shore(y) - off - Math.sin(y * 0.09) * 1.8), 0, 1), [240, 248, 246], a);
  }
  // rocks, ridges, trees; painted from the far side to the near one
  const things = [];
  const free = (x, y) => !F.sea || x < w - 150;
  const scatter = (count, kindOf, from, size) => {
    for (let n = 0, guard = 0; n < count && guard < count * 60; guard++) {
      const x = r() * w, y = r() * h, e = edgeAt(x, y);
      if (e < from || !free(x, y) || r() > smooth(from - 0.05, from + 0.25, e)) continue;
      things.push([kindOf, x, y, size[0] + r() * size[1]]);
      n++;
    }
  };
  const groves = (list) => list.forEach(([cx, cy, count]) => {
    for (let k = 0; k < count; k++) {
      const x = cx + (r() - 0.5) * 92, y = cy + (r() - 0.5) * 70, size = 7 + r() * 4;
      if (free(x, y)) things.push(['tree', x, y, size]);
    }
  });
  if (F.trees === 'groves') groves([[40, 46, 9], [w - 50, 40, 9], [36, h - 50, 10], [w - 60, h - 60, 11], [w - 190, 22, 5], [120, h - 26, 5]]);
  if (F.trees === 'few') { groves([[w / 2 - 60, 20, 5], [w / 2 + 130, h - 18, 5], [24, h / 2 + 90, 4]]); scatter(12, 'bush', 0.7, [3, 3]); }
  if (F.trees === 'dense') { scatter(300, 'tree', 0.72, [8, 6]); scatter(60, 'round', 0.66, [6, 5]); scatter(50, 'bush', 0.5, [2, 3]); }
  if (F.trees === 'pines') scatter(46, 'tree', 0.74, [7, 4]);
  if (F.rocks) scatter(F.rocks, 'rock', 0.62, [4, 7]);
  if (F.peaks) {
    for (let k = 0; k < 15; k++) things.push(['peak', (k + 0.3 + r() * 0.5) * (w / 15), 40 + r() * 26, 30 + r() * 24]);
    for (const x of [22, 60, w - 24, w - 66]) things.push(['peak', x, 130 + r() * 60, 26 + r() * 14]);
    for (const x of [30, 84, w - 40, w - 96, w - 150]) things.push(['peak', x, h - 26 - r() * 20, 26 + r() * 12]);
  }
  things.sort((p, q) => p[2] - q[2]);
  const ink = [58, 48, 36];
  for (const [what, x, y, k] of things) {
    const box = [x - k * 1.7, y - k * 2, x + k * 1.9, y + k * 1.6];
    if (what !== 'peak') img.paint(cov1(S.ellipse(x + 2, y + k * 0.9, k * 0.8, k * 0.25)), [50, 60, 44], 0.32, ...box);
    if (what === 'tree') {
      img.paint(cov1(S.rect(x, y + k * 0.7, 1.1, k * 0.35)), hex('#4c4028'), 1, ...box);
      const dark = kind === 'forest' ? 0.16 : 0;
      for (const [dy, m] of [[0.3, 1], [-0.35, 0.78], [-0.95, 0.54]]) {
        const tier = S.poly([[x - k * 0.62 * m, y + k * (dy + 0.3)], [x, y + k * (dy - 0.6)], [x + k * 0.62 * m, y + k * (dy + 0.3)]]);
        img.paint(cov1(tier), (px, py) => {
          const c = mix(px < x ? hex('#6f8257') : hex('#5a6d46'), [30, 50, 30], dark);
          return winter && py < y + k * (dy + 0.12) ? mix(c, [240, 244, 246], 0.82) : c;
        }, 1, ...box);
      }
    } else if (what === 'round' || what === 'bush') {
      const c = what === 'round' ? hex('#6d8450') : hex('#8a9a62');
      img.paint(cov1(S.circle(x, y, k)), (px, py) => snow(mix(mix(c, [255, 255, 220], 0.2), mix(c, [30, 40, 20], 0.35), clamp((px - x + py - y) / k / 2 + 0.5, 0, 1)), 0.55), 1, ...box);
    } else if (what === 'rock') {
      const poly = [[-1, 0.5], [-0.75, -0.3], [-0.1, -0.75], [0.6, -0.45], [1, 0.2], [0.7, 0.65]].map(([a, b]) => [x + a * k * (0.85 + r() * 0.3), y + b * k * (0.85 + r() * 0.3)]);
      img.paint(cov1((px, py) => S.poly(poly)(px, py) - 0.9), ink, 0.8, ...box);
      img.paint(cov1(S.poly(poly)), (px, py) => snow(mix(hex('#c2b8a6'), hex('#857a69'), smooth(-0.5, 0.6, (px - x + py - y) / k)), py < y ? 0.75 : 0.2), 1, ...box);
    } else {
      // an engraved ridge: lit western face, hatched eastern one
      const top = [x + (r() - 0.5) * k * 0.3, y - k * (0.8 + r() * 0.35)], left = [x - k * 1.25, y + k * 0.35], right = [x + k * 1.3, y + k * 0.35], foot = [x + k * (r() * 0.5 - 0.1), y + k * 0.42];
      // broken skylines and a crooked spine
      const jag = (p, q, d) => [0, 0.24, 0.47, 0.71, 1].map((t, n) => [p[0] + (q[0] - p[0]) * t + (n % 4 ? (r() - 0.5) * k * d * 0.6 : 0), p[1] + (q[1] - p[1]) * t + (n % 4 ? (r() - 0.5) * k * d : 0)]);
      const west = jag(top, left, 0.3), east = jag(top, right, 0.3), spine = jag(top, foot, 0.22);
      const B = [x - k * 1.4, y - k * 1.5, x + k * 1.5, y + k * 0.7];
      img.paint(cov1(S.poly([...west, ...spine.slice(1).reverse()])), (px, py) => (winter || k > 40) && py < y - k * 0.55 + Math.sin(px * 0.7) * 3 ? [240, 242, 242] : hex('#c9bda6'), 1, ...B);
      img.paint(cov1(S.poly([...east, ...spine.slice(1).reverse()])), (px, py) => mix((winter || k > 40) && py < y - k * 0.7 + Math.sin(px * 0.6) * 3 ? [206, 214, 220] : hex('#8b7d68'), ink, Math.sin((px - py) * 1.1) > 0.55 ? 0.3 : 0), 1, ...B);
      for (const [edge, t] of [[west, 1.5], [east, 1.8], [spine, 1]]) for (let n = 0; n + 1 < edge.length; n++) img.paint(cov1(S.line(...edge[n], ...edge[n + 1], t)), ink, 0.8, ...B);
    }
  }
  img.paint((x, y) => {
    const dx = Math.abs(x - w / 2) / (w / 2), dy = Math.abs(y - h / 2) / (h / 2);
    return smooth(0.8, 1.1, Math.pow(dx ** 4 + dy ** 4, 0.25)) * 0.3;
  }, winter ? [70, 84, 98] : [40, 50, 34]);
  return img;
}
// A soldier seen from above, facing up: helmet, shoulders, shield and weapon. One picture serves every state:
// what is painted in this magenta takes the colour of the state in the game (clients/defold/main/sprites/soldier.fp).
// Designed on a 20 x 28 grid and drawn three times larger, so that a close camera still sees a clean picture.
const MARK = [255, 0, 255], SHARP = 3;
function large(w, h) {
  const img = new Img(w * SHARP, h * SHARP);
  const paint = (shape, c, alpha = 1) => img.paint(cov1((x, y) => shape(x / SHARP, y / SHARP) * SHARP), typeof c === 'function' ? (x, y) => c(x / SHARP, y / SHARP) : c, alpha);
  const rimmed = (shape, c, rim = [250, 247, 238], t = 0.9) => { paint((x, y) => shape(x, y) - t, rim); paint(shape, c); };
  return { img, paint, rimmed };
}
const shade = (c, k) => (x, y) => mix(typeof c === 'function' ? c(x, y) : c, [0, 0, 0], clamp((y - 8) / 20, 0, 1) * k);
const STEEL = '#b9bcc0', BRONZE = '#c89a4c', WOOD = '#6a4a2c';
function helm(p, x, y, metal, crest) {
  p.paint(S.circle(x, y + 0.3, 2.75), [26, 18, 12], 0.8);
  p.paint(S.circle(x, y, 2.3), (px, py) => mix(hex(metal), [255, 255, 255], clamp(0.55 - Math.hypot(px - x + 0.9, py - y + 1) * 0.28, 0, 0.55)));
  if (crest) p.paint(S.line(x, y - 2, x, y + 2.7, 1), hex(crest));
}
// The dark edge that lifts a small figure off the grass, and the shade it stands in.
const EDGE = [30, 20, 12];
const shadow = (p, x, y, rx, ry) => { for (let i = 0; i < 4; i++) p.paint(S.ellipse(x, y, rx + 2.1 - i * 0.7, ry + 2.1 - i * 0.7), [16, 14, 8], 0.13); };
function pole(p, x, y0, y1, long) {
  p.paint(S.line(x, y0 + 0.4, x, y1 - 0.6, long ? 1.9 : 2.1), EDGE, 0.75);
  p.paint(S.line(x, y0, x, y1, long ? 0.95 : 1.05), hex(WOOD));
  p.paint(S.poly([[x, y1 - 3.4], [x + 1.25, y1 + 0.6], [x, y1 + 1.8], [x - 1.25, y1 + 0.6]]), [226, 230, 234]);
}
function steed(p, coat, mane, step) {
  shadow(p, 10, 15.6, 3.9, 9.6);
  // legs show beside the body while it trots
  for (const [x, y, s] of [[6.6, 9.6, 1], [13.4, 9.6, -1], [6.7, 21.6, -1], [13.3, 21.6, 1]]) {
    if (step) p.paint(S.line(x, y, x + (x < 10 ? -0.3 : 0.3), y - 2.6 * s * step, 1.7), EDGE);
  }
  const body = S.union(S.ellipse(10, 16.4, 3.9, 9.4), S.ellipse(10 + step * 0.35, 6.6, 2.1, 4.4));
  p.rimmed(body, shade(hex(coat), 0.25), EDGE, 0.8);
  p.paint(S.line(10, 25, 10.6, 27.4, 1.5), hex(mane));
  p.paint(S.line(10, 4.6, 10, 11.4, 1.1), hex(mane));
  p.paint(S.union(S.line(8.7, 4.6, 8.3, 3.2, 0.8), S.line(11.3, 4.6, 11.7, 3.2, 0.8)), hex(mane));
  p.paint(S.rect(10, 16.6, 3.7, 3.2, 1.2), hex('#7c2f22'));
}
// pose: '' he stands, 'a' and 'b' the left and the right foot forward, 'hit' he strikes.
function soldier(weapon, pose = '') {
  const p = large(20, 28);
  const { paint, rimmed } = p;
  const step = pose === 'a' ? 1 : pose === 'b' ? -1 : 0, hit = pose === 'hit' ? 1 : 0;
  // lit from above left, darker behind: the coat stays full of colour
  const cloth = (x, y) => (y < 14 ? mix(MARK, [255, 255, 255], clamp((14 - y) / 9, 0, 1) * 0.2) : mix(MARK, [0, 0, 0], clamp((y - 14) / 9, 0, 1) * 0.3));
  if (weapon === 'dog') {
    rimmed(S.union(S.ellipse(10, 16, 2.9, 7.2), S.ellipse(10, 7, 2.2, 3.7), S.line(10, 22, 12, 26.6, 1.2)), shade(hex('#5d4c3c'), 0.3));
    paint(S.union(S.poly([[8.2, 7.6], [7, 10], [9, 9]]), S.poly([[11.8, 7.6], [13, 10], [11, 9]])), hex('#2f251c'));
    paint(S.rect(10, 11.4, 2.7, 1.2, 0.4), MARK);
    return p.img;
  }
  const mounted = weapon === 'horse' || weapon === 'horsebow';
  if (mounted) steed(p, weapon === 'horse' ? '#6d4e36' : '#94714c', weapon === 'horse' ? '#2d2018' : '#54391f', step);
  else {
    shadow(p, 10, 15.8, 5.2, 4.6);
    for (const [x, s] of [[7.7, 1], [12.3, -1]]) {
      const y = 15.6 - s * step * 4.3 + (step ? 0 : s * 0.6);
      if (step || hit) rimmed(S.ellipse(x, y, 1.35, 2.3), hex('#6b4527'), EDGE, 0.5);
    }
  }
  // what is held behind or beside the body
  if (weapon === 'spear' || weapon === 'guard') pole(p, hit ? 13.6 : 15.4, hit ? 21 : 27, hit ? 3.6 : 7.4);
  if (weapon === 'pike') { pole(p, 14.6, 27.4, 0.4, true); paint(S.line(12.6, 9, 12.6, 1.4, 0.7), hex(WOOD), 0.7); }
  if (weapon === 'horse') pole(p, hit ? 13.8 : 14.8, hit ? 20 : 25, hit ? 3.6 : 6.4);
  if (weapon === 'javelin') { pole(p, 15.2, 20, 4.4); pole(p, 17, 21.6, 6.2); }
  if (weapon === 'sword') {
    const [ax, ay, bx, by] = hit ? [13, 10.6, 9.6, 2.6] : [15, 13.6, 17, 6.6];
    paint(S.line(ax, ay, bx, by, 2.6), EDGE, 0.8);
    paint(S.line(ax, ay, bx, by, 1.5), [234, 238, 242]);
    paint(S.line(ax - 1.4, ay - 0.2, ax + 1.5, ay + 0.2, 1.2), hex('#8a6430'));
  }
  // shoulders in the colour of the state inside a light rim: from afar a man is still a coloured dot
  const r = mounted ? 4.2 : 5.1;
  // the shoulders turn against the step and into the blow
  const turn = step * 0.16 - hit * 0.32, cs = Math.cos(turn), sn = Math.sin(turn);
  const body = (x, y) => { const dx = x - 10, dy = y - 15.6; return S.ellipse(0, 0, r + 0.8, r - 0.5)(dx * cs + dy * sn, dy * cs - dx * sn); };
  rimmed(body, cloth, EDGE, mounted ? 0.8 : 1);
  if (weapon === 'guard') paint((x, y) => Math.abs(body(x, y) + 0.7) - 0.45, [244, 200, 96]);
  paint(S.arc(10, 15.6, r - 0.6, 0.9, 0.15 * Math.PI, 0.85 * Math.PI), [0, 0, 0], 0.16);
  // shields: tall and curved, round, small
  if (weapon === 'sword') {
    rimmed(S.rect(5.4, 11.6, 3.6, 1.8, 0.9), [240, 208, 136], EDGE, 0.55);
    paint(S.rect(5.4, 11.6, 2.9, 1.15, 0.6), cloth);
    paint(S.circle(5.4, 11.4, 0.95), hex(STEEL));
  }
  if (weapon === 'spear' || weapon === 'guard') {
    rimmed(S.ellipse(5.8, 11.8, 3.9, 2.3), weapon === 'guard' ? [255, 224, 140] : [236, 200, 122], EDGE, 0.55);
    paint(S.ellipse(5.8, 11.8, 3.1, 1.6), cloth);
    paint(S.circle(5.8, 11.6, 0.9), hex(BRONZE));
  }
  if (weapon === 'pike') { rimmed(S.ellipse(6, 13.4, 2.6, 2), cloth, EDGE, 0.6); }
  if (weapon === 'javelin') { rimmed(S.ellipse(5.8, 12.4, 2.9, 1.8), hex('#d2b07c'), EDGE, 0.55); }
  if (weapon === 'horse') { rimmed(S.circle(6, 14, 2.2), cloth, EDGE, 0.55); }
  if (weapon === 'bow' || weapon === 'horsebow') {
    const y = weapon === 'bow' ? 11.4 : 13;
    paint(S.arc(10, y, 7.4, 1.5, -0.84 * Math.PI, -0.16 * Math.PI), hex('#50341c'));
    paint(S.line(3.6, y - 3.5, 16.4, y - 3.5, 0.45), [240, 234, 214], 0.85);
    paint(S.line(10, y + 2, 10, y - 8.6, 0.7), hex(WOOD));
    paint(S.poly([[10, y - 10.6], [10.9, y - 8.2], [9.1, y - 8.2]]), [228, 232, 236]);
  }
  if (weapon === 'sword') helm(p, 10, 15.4, STEEL, '#a02a1c');
  else if (weapon === 'guard') helm(p, 10, 15.4, '#e2b650', '#f4ead0');
  else if (weapon === 'bow' || weapon === 'javelin' || weapon === 'horsebow') helm(p, 10, 15.4, weapon === 'javelin' ? '#8c6a40' : '#6e4d30', null);
  else helm(p, 10, 15.4, BRONZE, weapon === 'pike' ? null : '#3a2a20');
  return p.img;
}
// Who has fallen: a man on the ground with his shield beside him.
function fallenMan() {
  const p = large(24, 24);
  p.paint(S.ellipse(12, 13, 8.4, 5.6), [44, 34, 22], 0.28);
  p.paint(S.union(S.line(11, 14, 5.6, 18.6, 1.9), S.line(12.6, 14.6, 9.6, 20.4, 1.9)), hex('#8a6a4c'));
  p.paint(S.union(S.line(13, 9.6, 8.4, 8, 1.6), S.line(15.4, 11.4, 19.4, 14.2, 1.6)), hex('#a07c5a'));
  p.paint(S.ellipse(13.4, 11.8, 3.7, 3.3), (x, y) => mix(MARK, [0, 0, 0], 0.28));
  p.paint(S.circle(16.8, 7.8, 2.2), hex('#8f7a58'));
  p.rimmed(S.ellipse(5.4, 11.6, 2.7, 2.3), (x, y) => mix(MARK, [0, 0, 0], 0.2), [176, 146, 92], 0.5);
  p.paint(S.line(15, 20.4, 21.4, 17.4, 0.8), hex(WOOD));
  return p.img;
}
// Elephants, chariots and engines: bigger than a man, seen from above, facing up.
function beastOfWar(kind) {
  const p = large(40, 52);
  const { paint, rimmed } = p;
  if (kind === 'elephant') {
    const skin = '#85878c';
    rimmed(S.union(S.ellipse(20, 30, 11, 17), S.ellipse(20, 13, 7, 8), S.ellipse(11, 14.5, 5.4, 6.4), S.ellipse(29, 14.5, 5.4, 6.4), S.line(20, 6, 21, 1.5, 3)), shade(hex(skin), 0.2), EDGE, 1.1);
    paint(S.union(S.ellipse(11, 14.5, 3.6, 4.6), S.ellipse(29, 14.5, 3.6, 4.6)), hex('#9b8f90'));
    paint(S.union(S.line(15.5, 8, 14, 2, 1.8), S.line(24.5, 8, 26, 2, 1.8)), [252, 250, 240]);
    paint(S.rect(20, 30, 9.4, 11, 2), hex('#7c2f22'));
    paint((x, y) => Math.abs(S.rect(20, 30, 8.4, 10, 1.6)(x, y)) - 0.4, hex('#e2b65a'));
    paint(S.rect(20, 30, 6.6, 7.6, 1.2), hex('#5a3a22'));
    paint((x, y) => Math.abs(S.rect(20, 30, 6.6, 7.6, 1.2)(x, y)) - 0.6, hex('#8d6236'));
    for (const [x, y] of [[17.4, 26.6], [22.6, 27.2], [20, 33]]) { paint(S.ellipse(x, y, 2.9, 2.3), MARK); paint(S.circle(x, y, 1.3), hex(BRONZE)); }
    paint(S.ellipse(20, 17.4, 2.4, 1.9), MARK);
    paint(S.circle(20, 17.4, 1.1), hex('#6a4a30'));
  } else if (kind === 'chariot') {
    for (const x of [14, 26]) {
      rimmed(S.union(S.ellipse(x, 15.4, 3.6, 9), S.ellipse(x, 6, 2, 4.2)), shade(hex(x < 20 ? '#6d4e36' : '#7e5c40'), 0.25));
      paint(S.line(x, 3.6, x, 10, 1), hex('#2d2018'));
    }
    paint(S.line(20, 16, 20, 34, 1.6), hex('#3c2a1a'));
    paint(S.line(12, 14.6, 28, 14.6, 1.3), hex('#3c2a1a'));
    paint(S.union(S.rect(8.8, 39.6, 1.3, 6.4, 0.6), S.rect(31.2, 39.6, 1.3, 6.4, 0.6)), hex('#2f2013'));
    paint(S.line(8, 39.6, 32, 39.6, 1.2), hex('#6a4a2c'));
    rimmed(S.rect(20, 38.6, 8.2, 6.4, 3), MARK, [240, 206, 130], 1);
    paint(S.rect(20, 39.4, 6.2, 4.6, 2), hex('#4c3420'));
    for (const [x, c] of [[17, BRONZE], [23.2, STEEL]]) { paint(S.ellipse(x, 39, 2.9, 2.3), MARK); paint(S.circle(x, 39, 1.5), hex(c)); }
  } else {
    rimmed(S.union(S.rect(20, 28, 3, 18, 1), S.rect(20, 40, 9, 2.4, 1)), hex('#7a5230'));
    paint(S.union(S.line(18.6, 12, 18.6, 44, 0.5), S.line(21.4, 12, 21.4, 44, 0.5)), hex('#4c3018'));
    paint(S.arc(20, 26, 15, 3, -0.88 * Math.PI, -0.12 * Math.PI), hex('#4c3018'));
    paint(S.line(6, 20.5, 34, 20.5, 0.8), [240, 232, 210]);
    paint(S.union(S.line(20, 34, 20, 6, 1.5), S.poly([[20, 1], [22.6, 8], [17.4, 8]])), [60, 50, 40]);
    for (const x of [12, 28]) { rimmed(S.ellipse(x, 42, 4, 3.4), MARK); paint(S.circle(x, 42, 1.9), hex(BRONZE)); }
  }
  return p.img;
}
// The city and what is brought against it, seen from above. The outer side of a wall is the lower edge of its picture.
// A part of the wall is 72 m long, 176 units of the field; the gate and a breach are 26 m wide (see WallSpec of the core).
const STONE = ['#cbbfa6', '#a8997e', '#7f715a'].map(hex);
const WALL_W = 176, WALL_H = 44, GATE_HALF = 32;
function masonry(seed) {
  return (x, y) => {
    const row = Math.floor(y / 4.6), n = fbm(x * 0.35, y * 0.35, seed, 2);
    const joint = Math.min(Math.abs(((x + (row % 2) * 4.5) % 9) - 0.3), Math.abs((y % 4.6) - 0.2));
    return mix(mix(STONE[1], STONE[0], 0.3 + n * 0.8), STONE[2], joint < 0.45 ? 0.6 : 0);
  };
}
// kind: whole, gate (shut), open (gate broken), breach
function wallPart(kind) {
  const p = large(WALL_W, WALL_H), mid = WALL_W / 2, r = rng(kind === 'breach' ? 91 : 17), stone = masonry(5);
  const hole = kind !== 'whole';
  const edge = (y) => GATE_HALF + (kind === 'breach' ? (fbm(y * 0.32, 3, 77, 2) - 0.5) * 16 : 0);
  const solid = (x, y) => !hole || Math.abs(x - mid) > edge(y);
  const only = (shape) => (x, y) => (solid(x, y) ? shape(x, y) : 9);
  // the shadow it throws outwards
  p.paint(only((x, y) => Math.max(34 - y, y - 43)), [38, 34, 24], 0.34);
  p.paint(only((x, y) => Math.max(7 - y, y - 36)), hex('#4c4334'));
  p.paint(only((x, y) => Math.max(8 - y, y - 35)), stone);
  // the walk behind the battlements, worn by feet
  p.paint(only((x, y) => Math.max(11 - y, y - 26)), (x, y) => mix(hex('#c9b893'), hex('#b19f7a'), fbm(x * 0.16, y * 0.3, 9, 3)));
  p.paint(only((x, y) => Math.abs(y - 26.4) - 0.5), hex('#6b5d46'), 0.8);
  p.paint(only((x, y) => Math.abs(y - 10.8) - 0.4), hex('#6b5d46'), 0.6);
  for (let x = 4; x < WALL_W; x += 8.8) {
    if (hole && Math.abs(x - mid) < GATE_HALF + (kind === 'breach' ? 9 : 4)) continue;
    p.paint(S.rect(x, 31.6, 2.9, 3.1, 0.5), hex('#574c3a'));
    p.paint(S.rect(x, 31, 2.5, 2.7, 0.4), (a, b) => mix([232, 222, 198], STONE[1], clamp((b - 28) / 7, 0, 1)));
  }
  if (kind === 'gate' || kind === 'open') {
    // the road through the gatehouse
    p.paint((x, y) => Math.max(Math.abs(x - mid) - GATE_HALF, 6 - y, y - 37), (x, y) => mix(hex('#8d7a58'), hex('#6f5f45'), fbm(x * 0.12, y * 0.2, 13, 3)));
    p.paint((x, y) => Math.max(GATE_HALF - 5 - Math.abs(x - mid), Math.abs(x - mid) - GATE_HALF, 6 - y, y - 37), [30, 24, 16], 0.35);
    if (kind === 'gate') {
      for (const s of [-1, 1]) {
        const cx = mid + s * GATE_HALF / 2;
        p.paint(S.rect(cx, 28, GATE_HALF / 2 + 0.2, 5.6, 0.6), hex('#2b1b0e'));
        p.paint(S.rect(cx, 27.6, GATE_HALF / 2 - 0.5, 4.8, 0.4), (x) => mix(hex('#8a5c33'), hex('#5d3a1d'), Math.abs((x * 0.36) % 1 - 0.5) < 0.12 ? 1 : 0.2));
        for (const d of [-9, 0, 9]) p.paint(S.rect(cx + d, 27.6, 0.9, 5, 0.2), hex('#2e2a28'));
      }
      p.paint(S.rect(mid, 24.4, 13, 1.2, 0.4), hex('#3a2412'));
      p.paint(S.rect(mid, 24.2, 12.6, 0.7, 0.3), hex('#a0713f'));
    } else {
      for (let i = 0; i < 26; i++) {
        const x = mid + (r() - 0.5) * 56, y = 8 + r() * 30, a = r() * Math.PI, l = 2 + r() * 6;
        p.paint(S.line(x - Math.cos(a) * l, y - Math.sin(a) * l, x + Math.cos(a) * l, y + Math.sin(a) * l, 1.1 + r()), mix(hex('#8a5c33'), hex('#2b1b0e'), r()));
      }
    }
  }
  if (kind === 'breach') {
    p.paint((x, y) => Math.max(Math.abs(x - mid) - GATE_HALF - 6, 2 - y, y - 43) + fbm(x * 0.2, y * 0.2, 41, 3) * 10 - 4, (x, y) => mix(hex('#a08f70'), hex('#786a50'), fbm(x * 0.3, y * 0.3, 8, 2)), 0.9);
    for (let i = 0; i < 90; i++) {
      const x = mid + (r() + r() - 1) * (GATE_HALF + 12), y = 4 + r() * 37, k = 1.1 + r() * 2.7;
      p.paint(S.circle(x + 0.6, y + 0.9, k), [40, 34, 24], 0.5);
      p.paint(S.poly([[x - k, y], [x - k * 0.2, y - k], [x + k, y - k * 0.3], [x + k * 0.5, y + k * 0.9], [x - k * 0.6, y + k * 0.7]]), mix(STONE[0], STONE[2], r()));
    }
  }
  return p.img;
}
function wallTower() {
  const p = large(48, 48), stone = masonry(23);
  p.paint(S.rect(24, 27, 19.5, 19.5, 3), [38, 34, 24], 0.34);
  p.paint(S.rect(24, 23, 18.6, 18.6, 2), hex('#4c4334'));
  p.paint(S.rect(24, 23, 17.6, 17.6, 1.4), stone);
  p.paint(S.rect(24, 23, 12.4, 12.4, 1), (x, y) => mix(hex('#b39a70'), hex('#8a7350'), fbm(x * 0.2, y * 0.2, 31, 3)));
  p.paint((x, y) => Math.abs(S.rect(24, 23, 12.4, 12.4, 1)(x, y)) - 0.5, hex('#574c3a'));
  for (let k = -1; k <= 1; k++) for (const [x, y] of [[24 + k * 11.6, 38], [24 + k * 11.6, 8], [9, 23 + k * 11.6], [39, 23 + k * 11.6]]) {
    p.paint(S.rect(x, y + 0.5, 2.9, 2.9, 0.5), hex('#574c3a'));
    p.paint(S.rect(x, y, 2.5, 2.5, 0.4), [226, 215, 190]);
  }
  p.paint(S.rect(24, 23, 3.4, 3.4, 0.4), hex('#3a2c1c'));  // the hatch
  return p.img;
}
// Roofs of tile with a lit and a shaded slope; an atrium, a temple.
function house(kind) {
  const [w, h] = { long: [58, 34], small: [36, 32], court: [54, 50], temple: [58, 84] }[kind];
  const p = large(w, h), r = rng(kind.length * 19), cx = w / 2, cy = h / 2 - 1;
  const tiles = (light) => (x, y) => mix(hex(light ? '#c9764b' : '#a35534'), hex('#6e3420'), (Math.abs((x * 0.42) % 1 - 0.5) < 0.13 ? 0.45 : 0) + fbm(x * 0.2, y * 0.2, 3, 2) * 0.3);
  const slab = (x, y, a, b) => { p.paint(S.rect(x + 1, y + 2.4, a + 0.6, b + 0.6, 1), [36, 32, 22], 0.35); p.paint(S.rect(x, y, a + 0.6, b + 0.6, 0.8), hex('#4e2616')); };
  const ridge = (x, y, a, b) => {
    slab(x, y, a, b);
    p.paint(S.rect(x, y - b / 2, a, b / 2, 0.3), tiles(true));
    p.paint(S.rect(x, y + b / 2, a, b / 2, 0.3), tiles(false));
    p.paint(S.line(x - a, y, x + a, y, 1.3), hex('#e0a27c'));
  };
  if (kind === 'long') ridge(cx, cy, 25, 12);
  if (kind === 'small') ridge(cx, cy, 14, 11.5);
  if (kind === 'court') {
    slab(cx, cy, 23, 20.6);
    p.paint(S.rect(cx, cy, 23, 20.6, 0.6), (x, y) => tiles(Math.abs(x - cx) / 23 > Math.abs(y - cy) / 20.6 ? x < cx : y < cy)(x, y));
    p.paint((x, y) => Math.abs(S.rect(cx, cy, 17, 14.6, 0.4)(x, y)) - 0.5, hex('#e0a27c'));
    p.paint(S.rect(cx, cy, 10.4, 8.4, 0.4), hex('#4e2616'));
    p.paint(S.rect(cx, cy, 9.4, 7.4, 0.4), hex('#d8c69c'));
    p.paint(S.rect(cx, cy, 4, 2.8, 0.4), hex('#5a93a8'));
    for (let i = 0; i < 4; i++) p.paint(S.circle(cx + (i % 2 ? 7 : -7), cy + (i < 2 ? 5 : -5), 1.9), hex('#5f7a44'));
  }
  if (kind === 'temple') {
    p.paint(S.rect(cx + 1, cy + 3, 27, 39, 1), [36, 32, 22], 0.35);
    for (let k = 0; k < 3; k++) p.paint(S.rect(cx, cy, 27 - k * 1.8, 39 - k * 1.8, 0.5), mix([196, 184, 158], [236, 228, 208], k / 2));
    for (let y = -33; y <= 33; y += 8.25) for (const s of [-1, 1]) p.paint(S.circle(cx + s * 20.4, cy + y, 2), [250, 246, 234]);
    for (let x = -13.6; x <= 14; x += 6.8) for (const s of [-1, 1]) p.paint(S.circle(cx + x, cy + s * 33, 2), [250, 246, 234]);
    p.paint(S.rect(cx - 8, cy, 8, 29, 0.2), (x, y) => mix(tiles(true)(y, x), [255, 255, 255], 0.06));
    p.paint(S.rect(cx + 8, cy, 8, 29, 0.2), (x, y) => tiles(false)(y, x));
    p.paint(S.line(cx, cy - 29, cx, cy + 29, 1.4), hex('#f0c894'));
  }
  return p.img;
}
// The ground of the city: beaten earth and worn paving, fading into the field at the edges of the tile.
function cityGround() {
  const w = 352, h = 220;
  return new Img(w, h).fill((x, y) => {
    const e = Math.min(x, w - x) / w;  // mirrored neighbours meet here
    const n = fbm(x * 0.02, y * 0.02, 61, 4), g = fbm(x * 0.4, y * 0.4, 62, 2);
    let c = mix(hex('#bfa878'), hex('#d3c096'), n);
    const row = Math.floor(y / 7), stone = Math.min(Math.abs(((x + (row % 2) * 6 + fbm(x * 0.1, row, 63, 2) * 5) % 12) - 0.5), Math.abs((y % 7) - 0.5));
    if (fbm(x * 0.013, y * 0.017, 64, 3) > 0.47) c = mix(c, stone < 0.8 ? hex('#a3906a') : hex('#cbbb97'), 0.26);
    c = mix(c, [120, 104, 74], (g - 0.5) * 0.4);
    return [...c.map((v) => clamp(v, 0, 255)), e < 0 ? 0 : 1];
  });
}
// The square: slabs round an altar.
function citySquare() {
  const p = large(130, 82), cx = 65, cy = 41;
  p.paint(S.rect(cx, cy, 62, 38, 5), hex('#8b7852'));
  p.paint(S.rect(cx, cy, 60.6, 36.6, 4), (x, y) => {
    const a = Math.floor(x / 8), b = Math.floor(y / 8), j = Math.min(x % 8, y % 8);
    return mix(mix(hex('#e2d6b6'), hex('#c4b288'), fbm(a * 3.1, b * 2.7, 71, 2)), hex('#96835c'), j < 0.6 ? 0.7 : 0);
  });
  p.paint((x, y) => Math.abs(S.ellipse(cx, cy, 24, 20)(x, y)) - 0.8, hex('#a34a32'), 0.7);
  p.paint((x, y) => Math.abs(S.ellipse(cx, cy, 20, 16)(x, y)) - 0.4, hex('#a34a32'), 0.6);
  p.paint(S.rect(cx + 0.8, cy + 1.6, 7, 5, 0.6), [40, 34, 22], 0.4);
  p.paint(S.rect(cx, cy, 6.6, 4.6, 0.5), [240, 232, 214]);
  p.paint(S.rect(cx, cy, 4.4, 2.6, 0.4), hex('#4b3a2a'));
  p.paint(S.circle(cx, cy, 1.7), hex('#e98a2e'));
  return p.img;
}
// What is brought to the wall; the head points up, towards the enemy.
function engineOfSiege(kind) {
  const p = large(...{ ram: [30, 62], tower: [46, 50], ladder: [12, 40] }[kind]);
  const { paint } = p;
  if (kind === 'ladder') {
    paint(S.union(S.line(3.4, 38, 3.4, 2, 1.7), S.line(8.8, 38, 8.8, 2, 1.7)), hex('#3c2614'));
    paint(S.union(S.line(3.4, 38, 3.4, 2, 1), S.line(8.8, 38, 8.8, 2, 1)), hex('#b58a54'));
    for (let y = 5; y < 38; y += 3.7) paint(S.line(3, y, 9.2, y, 1.1), hex('#8f6538'));
  } else if (kind === 'ram') {
    paint(S.rect(16, 36, 11.5, 23, 1), [36, 32, 22], 0.35);
    for (const y of [20, 34, 48]) paint(S.union(S.rect(4, y, 1.5, 4, 1), S.rect(26, y, 1.5, 4, 1)), hex('#2c1c10'));
    paint(S.line(15, 26, 15, 6, 4.4), hex('#3c2614'));
    paint(S.line(15, 26, 15, 6, 3.2), hex('#8d6236'));
    paint(S.poly([[11.8, 8], [12.6, 2.6], [15, 0.8], [17.4, 2.6], [18.2, 8]]), hex('#8f8a80'));  // the iron head
    paint(S.rect(15, 35, 10, 21, 0.8), hex('#3c2614'));
    paint(S.rect(10.4, 35, 4.8, 20, 0.4), (x, y) => mix(hex('#b08a58'), hex('#6f4c28'), Math.abs((y * 0.2) % 1 - 0.5) < 0.09 ? 1 : fbm(x * 0.3, y * 0.3, 12, 2) * 0.5));
    paint(S.rect(19.6, 35, 4.8, 20, 0.4), (x, y) => mix(hex('#8d6b42'), hex('#543819'), Math.abs((y * 0.2) % 1 - 0.5) < 0.09 ? 1 : fbm(x * 0.3, y * 0.3, 12, 2) * 0.5));
    paint(S.line(15, 15, 15, 55, 1.3), hex('#d3ad78'));
  } else {
    paint(S.rect(24.4, 28.4, 20, 19.4, 1), [36, 32, 22], 0.38);
    for (const y of [16, 40]) paint(S.union(S.rect(3.4, y, 1.8, 5, 1), S.rect(42.6, y, 1.8, 5, 1)), hex('#2c1c10'));
    paint(S.rect(23, 27, 19, 19, 0.8), hex('#3c2614'));
    paint(S.rect(23, 27, 18, 18, 0.4), (x, y) => mix(hex('#a47c4a'), hex('#6f4c28'), Math.abs((x * 0.22) % 1 - 0.5) < 0.08 ? 1 : fbm(x * 0.2, y * 0.2, 14, 2) * 0.5));
    paint((x, y) => Math.abs(S.rect(23, 27, 15.4, 15.4, 0.4)(x, y)) - 1.1, hex('#4c3018'));
    // hides on the front, the bridge that will fall on the wall
    paint(S.rect(23, 10, 17.6, 3, 1), hex('#7c4a34'));
    for (let x = 9; x < 40; x += 7) paint(S.line(x, 7.4, x, 12.6, 0.5), hex('#4a281a'));
    paint(S.rect(23, 4.4, 9, 3.6, 0.4), hex('#3c2614'));
    paint(S.rect(23, 4.4, 8.2, 2.9, 0.3), hex('#c49a62'));
    for (const [x, y] of [[16, 24], [30, 24], [16, 34], [30, 34], [23, 29]]) { paint(S.ellipse(x, y, 3.4, 2.7), MARK); paint(S.circle(x, y, 1.7), hex(BRONZE)); }
  }
  return p.img;
}
// The camp of the besiegers: a tent of hides from above, and a flame.
function campTent() {
  const p = large(40, 34);
  p.paint(S.rect(21, 19, 17, 13, 2), [36, 32, 22], 0.35);
  p.paint(S.rect(20, 17, 17, 13, 1.4), hex('#3c2614'));
  p.paint(S.rect(20, 10.8, 16, 5.8, 0.6), (x, y) => mix(hex('#eadbb6'), hex('#c4ac7c'), fbm(x * 0.2, y * 0.2, 81, 2)));
  p.paint(S.rect(20, 23.2, 16, 5.8, 0.6), (x, y) => mix(hex('#c9b184'), hex('#9a8156'), fbm(x * 0.2, y * 0.2, 82, 2)));
  p.paint(S.line(3, 17, 37, 17, 1.4), hex('#8b2f22'));
  for (const x of [11, 20, 29]) p.paint(S.line(x, 5.4, x, 28.6, 0.5), hex('#8d7347'), 0.7);
  p.paint(S.poly([[2.6, 17], [8, 12.6], [8, 21.4]]), hex('#4a2f1c'));
  return p.img;
}
function campFire() {
  const p = large(18, 26);
  p.paint(S.poly([[3, 23], [1.6, 15], [5, 10], [6, 4], [9.6, 1], [10, 8], [13, 7], [16.4, 15], [14.6, 23], [9, 25]]), (x, y) => mix(hex('#ffb347'), hex('#c8321a'), y / 26), 0.95);
  p.paint(S.poly([[5.6, 23], [6, 16], [9, 11], [12, 16], [12, 23], [9, 24.6]]), hex('#ffe9a0'));
  return p.img;
}
const dustPuff = () => new Img(64, 64).fill((x, y) => {
  const d = Math.hypot(x - 32, y - 32) / 32;
  const n = fbm(x * 0.09, y * 0.09, 23, 4);
  return [214, 200, 172, Math.pow(clamp(1 - d, 0, 1), 1.2) * clamp(n * 1.7 - 0.35, 0, 1)];
});
const dustGrains = () => {
  const img = new Img(64, 64), r = rng(31);
  for (let i = 0; i < 46; i++) {
    const a = r() * Math.PI * 2, d = Math.sqrt(r()) * 29, x = 32 + Math.cos(a) * d, y = 32 + Math.sin(a) * d, k = 0.7 + r() * 1.3;
    img.paint(cov1(S.circle(x, y, k)), [140, 122, 94], 0.35 + r() * 0.5, x - 3, y - 3, x + 3, y + 3);
  }
  return img;
};
// Missiles, head upwards, three times larger than they are shown: a dark rim, so that they are seen on grass, snow
// and stone alike.
function arrowShaft() {
  const p = large(6, 24);
  p.paint(S.union(S.line(3, 22, 3, 3, 2.2), S.poly([[3, 0], [5.4, 5.4], [0.6, 5.4]]), S.poly([[1, 23.6], [1, 17], [5, 17], [5, 23.6]])), [22, 15, 10], 0.9);
  p.paint(S.line(3, 21, 3, 4, 1), hex('#c79a5c'));
  p.paint(S.poly([[3, 1], [4.6, 4.8], [1.4, 4.8]]), hex('#e6e9ee'));
  p.paint(S.union(S.poly([[1.5, 23], [1.5, 18.6], [2.6, 17.6], [2.6, 22]]), S.poly([[4.5, 23], [4.5, 18.6], [3.4, 17.6], [3.4, 22]])), hex('#f6efdc'));
  return p.img;
}
function javelinShaft() {
  const p = large(6, 28);
  p.paint(S.union(S.line(3, 27, 3, 4, 2.3), S.poly([[3, 0], [5.2, 6.6], [0.8, 6.6]])), [22, 15, 10], 0.9);
  p.paint(S.line(3, 26.6, 3, 6, 1.1), hex('#b98a50'));
  p.paint(S.poly([[3, 1], [4.4, 6], [1.6, 6]]), hex('#eceff3'));
  return p.img;
}
// A stone from a sling: the bullet and the streak of its flight.
function slingStone() {
  const p = large(8, 16);
  p.paint(S.poly([[1.6, 4], [6.4, 4], [4.4, 16], [3.6, 16]]), hex('#efe9dc'), 0.38);
  p.paint(S.ellipse(4, 4, 3.6, 3.9), [20, 16, 12], 0.95);
  p.paint(S.ellipse(4, 4, 2.6, 2.9), hex('#cfcac0'));
  p.paint(S.ellipse(3.3, 3, 1.1, 1.1), hex('#ffffff'), 0.9);
  return p.img;
}
// The burning head of an arrow and the fire it draws behind.
const fireTrail = () => new Img(36, 108).fill((x, y) => {
  const v = y / 108, half = y < 24 ? 15 * Math.sqrt(clamp(1 - Math.pow((24 - y) / 24, 2), 0, 1)) : 15 * Math.pow(1 - (y - 24) / 84, 0.75);
  const lick = fbm(x * 0.13, y * 0.06, 57, 3);
  const d = half <= 0 ? 2 : Math.abs(x - 18 + (lick - 0.5) * 12 * v) / half;
  const heat = clamp(1.15 - d, 0, 1) * clamp(1.25 - v, 0, 1);
  const c = heat > 0.6 ? mix(hex('#ffb23c'), hex('#fff6cc'), clamp((heat - 0.6) / 0.35, 0, 1)) : mix(hex('#d6380f'), hex('#ffb23c'), heat / 0.6);
  return [c[0], c[1], c[2], clamp(heat * 1.9, 0, 1) * clamp(1.08 - v * 0.9 + (lick - 0.5) * 0.5, 0, 1)];
});
// The light a fire throws round itself; it is added to the picture.
const glowDisc = () => new Img(64, 64).fill((x, y) => {
  const d = clamp(1 - Math.hypot(x - 31.5, y - 31.5) / 31, 0, 1);
  return [255, 255, 255, d * d * (0.55 + 0.45 * d)];
});
// An arrow standing in the ground: the shaft and the feathers.
function arrowStuck() {
  const p = large(8, 20);
  p.paint(S.line(4, 18, 4, 5, 1.8), [40, 29, 19]);
  p.paint(S.union(S.line(4, 8, 2, 4.4, 1.1), S.line(4, 8, 6, 4.4, 1.1), S.line(4, 5, 2, 1.6, 1.1), S.line(4, 5, 6, 1.6, 1.1)), [240, 230, 206]);
  return p.img;
}
function waterTile() {
  return new Img(128, 32).fill((x, y) => {
    const w = Math.sin(x * 0.2 + Math.sin(y * 0.4) * 2) * 0.5 + 0.5;
    let c = mix(hex('#3f78a6'), hex('#5d9cc4'), w * 0.6);
    const edge = Math.min(y, 32 - y);
    c = mix(hex('#d8cfae'), c, smooth(0, 5, edge));
    return c;
  });
}
function fordTile() {
  return new Img(64, 32).fill((x, y) => {
    const n = fbm(x * 0.2, y * 0.2, 21, 3);
    return mix(hex('#d9c592'), hex('#bda56f'), n);
  });
}
// ------------------------------------------------------------------ output
function atlasText(images) {
  return images.map((p) => `images {\n  image: "${p}"\n}\n`).join('') + 'margin: 2\nextrude_borders: 2\ninner_padding: 0\n';
}

function battlePictures() {
  const bDir = path.join(ASSETS, 'battle');
  const files = [];
  const battle = { water: waterTile(), ford: fordTile(), dust: dustPuff(), grains: dustGrains(), arrow_shaft: arrowShaft(), arrow_stuck: arrowStuck(), javelin_shaft: javelinShaft(), sling_stone: slingStone(), fire_trail: fireTrail(), glow: glowDisc(), soldier_fallen: fallenMan() };
  for (const weapon of ['spear', 'sword', 'bow', 'horse', 'pike', 'javelin', 'horsebow', 'dog', 'guard']) for (const pose of weapon === 'dog' ? [''] : ['', 'a', 'b', 'hit']) battle[`soldier_${weapon}${pose && '_' + pose}`] = soldier(weapon, pose);
  for (const kind of ['elephant', 'chariot', 'ballista']) battle[`soldier_${kind}`] = beastOfWar(kind);
  for (const kind of ['whole', 'gate', 'open', 'breach']) battle[`wall_${kind}`] = wallPart(kind);
  for (const kind of ['long', 'small', 'court', 'temple']) battle[`house_${kind}`] = house(kind);
  for (const kind of ['ram', 'tower', 'ladder']) battle[`siege_${kind}`] = engineOfSiege(kind);
  Object.assign(battle, { wall_tower: wallTower(), city_ground: cityGround(), city_square: citySquare(), camp_tent: campTent(), camp_fire: campFire() });
  for (const [name, img] of Object.entries(battle)) {
    img.save(path.join(bDir, `${name}.png`));
    files.push(`/assets/battle/${name}.png`);
  }
  fs.writeFileSync(path.join(ASSETS, 'battle.atlas'), atlasText(files));
  console.log(`Generated ${files.length} battle images and battle.atlas`);
  return files;
}

function main() {
  if (flag('--map', '')) return maps();
  const out = { ui: [], battle: [] };
  const preview = [];
  if (args.includes('--battle-only')) return battlePictures();
  const uiDir = path.join(ASSETS, 'ui');
  const iconsOnly = args.includes('--icons-only');
  const sprites = icons();
  for (const [name, fn] of Object.entries(UI)) {
    out.ui.push('/assets/ui/' + name + '.png');
    if (iconsOnly) continue;
    const img = fn();
    img.save(path.join(uiDir, name + '.png'));
    preview.push(img);
  }
  for (const [name, img] of Object.entries(sprites)) {
    img.save(path.join(uiDir, 'icon_' + name + '.png'));
    out.ui.push('/assets/ui/icon_' + name + '.png');
    preview.push(img);
  }
  fs.writeFileSync(path.join(ASSETS, 'ui.atlas'), atlasText(out.ui));
  if (iconsOnly || args.includes('--ui-only')) {
    console.log('Generated ' + (iconsOnly ? Object.keys(sprites).length + ' icons' : out.ui.length + ' ui images') + ' and ui.atlas');
    return;
  }

  out.battle = battlePictures();

  const fDir = path.join(ASSETS, 'fields');
  fs.mkdirSync(fDir, { recursive: true });
  const fields = [];
  for (const kind of Object.keys(FIELDS)) {
    for (const winter of kind === 'meadow' ? [false] : [false, true]) {
      const name = `field_${kind}${winter ? '_winter' : ''}`;
      new Worker(__filename, { workerData: { kind, winter, file: path.join(fDir, `${name}.png`) } });  // drawn in parallel
      fields.push(`/assets/fields/${name}.png`);
    }
  }
  fs.writeFileSync(path.join(ASSETS, 'fields.atlas'), atlasText(fields));

  const mapPreviews = maps();

  contactSheet(preview, mapPreviews);
  console.log(`art: ${out.ui.length} ui images, ${out.battle.length} battle images, ${mapPreviews.length} maps; preview ${PREVIEW}`);
}

// The maps of the campaigns, all or one (--map <scenario>).
function maps() {
  const mapsData = path.join(CLIENT, 'data', 'maps');
  fs.mkdirSync(mapsData, { recursive: true });
  const mapPreviews = [];
  for (const name of flag('--map', '') ? [flag('--map', '')] : Object.keys(LAYOUTS)) {
    const scenario = JSON.parse(fs.readFileSync(path.join(ROOT, 'content', 'scenarios', name, `${name}.json`), 'utf8'));
    let built = buildMap(name, scenario);
    if (flag('--neighbors', '') === name) {
      // derive the road graph from the drawn borders and store it in the scenario
      scenario.provinces.forEach((p, i) => { p.neighbors = built.adjacency[i]; });
      fs.writeFileSync(path.join(ROOT, 'content', 'scenarios', name, `${name}.json`), JSON.stringify(scenario, null, 2) + '\n');
      built = buildMap(name, scenario);
    }
    const { img, snow, masks, borders, outlines, layout, adjacency, areas } = built;
    scenario.provinces.forEach((p, i) => {
      const missing = p.neighbors.filter((nb) => !adjacency[i].includes(nb));
      if (missing.length) console.warn(`warning: ${name}: ${p.key} has roads without a shared border: ${missing.join(', ')}`);
    });
    if (process.argv.includes('--stats')) scenario.provinces.forEach((p, i) => console.log(p.key, areas[i], adjacency[i].join(',')));
    const dir = path.join(ASSETS, 'maps');
    img.save(path.join(dir, `${name}_base.png`));
    snow.save(path.join(dir, `${name}_snow.png`));
    const files = [`/assets/maps/${name}_base.png`, `/assets/maps/${name}_snow.png`];
    masks.forEach((m, i) => {
      m.img.save(path.join(dir, `${name}_p${i + 1}.png`));
      files.push(`/assets/maps/${name}_p${i + 1}.png`);
    });
    for (const [list, suffix] of [[borders, (b) => `b${b.pair[0]}_${b.pair[1]}`], [outlines, (o, i) => `o${i + 1}`]]) {
      list.forEach((m, i) => {
        const file = `${name}_${suffix(m, i)}.png`;
        m.img.save(path.join(dir, file));
        files.push(`/assets/maps/${file}`);
      });
    }
    fs.writeFileSync(path.join(ASSETS, `map_${name}.atlas`), atlasText(files));
    fs.writeFileSync(path.join(mapsData, `${name}.json`), JSON.stringify(layout, null, 1) + '\n');
    mapPreviews.push(img);
  }
  return mapPreviews;
}

// contact sheet: UI + icons on a neutral background, then the maps
function contactSheet(preview, mapPreviews) {
  const cols = 12, cellPx = 72;
  const rows = Math.ceil(preview.length / cols);
  const sheetW = Math.max(cols * cellPx, ...mapPreviews.map((m) => m.w)), sheetH = rows * cellPx + mapPreviews.reduce((h, m) => h + m.h + 8, 0);
  const sheet = new Img(sheetW, sheetH).fill(() => hex('#5a5048'));
  const blit = (src, ox, oy) => {
    for (let y = 0; y < src.h; y++) {
      for (let x = 0; x < src.w; x++) {
        const s = (y * src.w + x) * 4, tx = ox + x, ty = oy + y;
        if (tx >= sheet.w || ty >= sheet.h) continue;
        const d = (ty * sheet.w + tx) * 4, a = src.d[s + 3];
        for (let k = 0; k < 3; k++) sheet.d[d + k] = src.d[s + k] * a + sheet.d[d + k] * (1 - a);
      }
    }
  };
  preview.forEach((img, i) => {
    const sc = Math.min(1, (cellPx - 8) / Math.max(img.w, img.h));
    if (sc < 1) {
      const small = new Img(Math.round(img.w * sc), Math.round(img.h * sc));
      for (let y = 0; y < small.h; y++) for (let x = 0; x < small.w; x++) {
        const s = (Math.floor(y / sc) * img.w + Math.floor(x / sc)) * 4, d = (y * small.w + x) * 4;
        for (let k = 0; k < 4; k++) small.d[d + k] = img.d[s + k];
      }
      img = small;
    }
    blit(img, (i % cols) * cellPx + 4, Math.floor(i / cols) * cellPx + 4);
  });
  let top = rows * cellPx;
  for (const img of mapPreviews) { blit(img, 0, top); top += img.h + 8; }
  sheet.save(path.resolve(ROOT, PREVIEW));
}

if (isMainThread) main();
else battleField(workerData.kind, workerData.winter).save(workerData.file);
