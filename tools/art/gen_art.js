#!/usr/bin/env node
// Procedural art for the Defold client: UI kit (9-slice panels and buttons), icons, campaign
// maps (territories, coast, relief, roads, rivers) and the battle field. No external art and
// no dependencies; the output is deterministic (fixed seeds), so the generator is the source
// of truth: change it and rerun, never edit the PNGs by hand.
//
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
const { write, decode } = require('./png');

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

// ------------------------------------------------------------------ icons
// Authored on a 64x64 grid; parts are drawn in order, the outline hugs the union of body parts.
const ICON_SIZE = 48;
const OUTLINE = [0x2e, 0x22, 0x18];
const P = (sd, col, o = {}) => ({ sd, col: hex(col), ...o });
const D = (sd, col) => ({ sd, col: hex(col), detail: true });

function renderIcon(parts, size = ICON_SIZE) {
  const k = size / 64;
  const SS = 4;
  const img = new Img(size, size);
  const body = parts.filter((p) => !p.detail);
  const out = 2.6;
  for (let py = 0; py < size; py++) {
    for (let px = 0; px < size; px++) {
      let r = 0, g = 0, b = 0, a = 0;
      for (let sy = 0; sy < SS; sy++) {
        for (let sx = 0; sx < SS; sx++) {
          const x = (px + (sx + 0.5) / SS) / k, y = (py + (sy + 0.5) / SS) / k;
          let col = null;
          let minBody = Infinity;
          for (const p of body) minBody = Math.min(minBody, p.sd(x, y));
          if (minBody < out) col = OUTLINE;
          for (const p of parts) {
            if (p.sd(x, y) < 0) {
              if (p.detail && minBody >= 0) continue;
              // vertical shading: lighter top, darker bottom
              const shade = 1.12 - (y / 64) * 0.24;
              col = p.flat ? p.col : p.col.map((v) => clamp(v * shade, 0, 255));
            }
          }
          if (col) {
            r += col[0];
            g += col[1];
            b += col[2];
            a += 1;
          }
        }
      }
      const i = (py * size + px) * 4;
      const n = SS * SS;
      if (a > 0) {
        img.d[i] = r / a;
        img.d[i + 1] = g / a;
        img.d[i + 2] = b / a;
      }
      img.d[i + 3] = a / n;
    }
  }
  return img;
}

const GOLD = '#e8b443', GOLD_D = '#b07a1f', BRONZE = '#b8743a', STEEL = '#c9d0d6', STEEL_D = '#8b959e';
const WOOD = '#8a5a32', RED = '#b8392b', GREEN = '#6f9a45', PAPER = '#efe2bf', STONE = '#b9ad98', STONE_D = '#8c8170';
const WHEAT = '#e0b552', BLUE = '#4f78b0', WHITE = '#f4efe2';

function horseHead(lance) {
  const head = S.poly([[18, 54], [22, 30], [30, 16], [38, 10], [46, 14], [52, 24], [50, 30], [42, 30], [38, 40], [36, 54]]);
  const parts = [
    P(head, '#9a6a44'),
    P(S.poly([[30, 16], [34, 6], [38, 12]]), '#9a6a44'),
    D(S.poly([[22, 30], [30, 16], [38, 10], [34, 24], [26, 40], [20, 52]]), '#5a3a22'),
    D(S.circle(42, 20, 2.2), '#1e140c'),
  ];
  if (lance) parts.unshift(P(S.line(6, 58, 58, 6, 4), WOOD), P(S.poly([[52, 6], [60, 4], [58, 12]]), STEEL));
  return parts;
}

// A small temple with the sign of its god in front.
const templeWith = (roof, sign) => [
  P(S.poly([[6, 26], [32, 8], [58, 26]]), roof),
  P(S.rect(32, 29, 24, 3), WHITE),
  ...[14, 26, 38, 50].map((x) => P(S.rect(x, 42, 3, 11), WHITE)),
  P(S.rect(32, 56, 27, 4, 1), STONE),
  ...sign,
];

const ICONS = {
  city: () => [P(S.poly([[8, 26], [32, 10], [56, 26]]), WHITE), P(S.rect(32, 30, 22, 3), WHITE), ...[16, 26.5, 37.5, 48].map((x) => P(S.rect(x, 42, 2.8, 10), WHITE)), P(S.rect(32, 55, 25, 3.4), WHITE)],
  workshop: () => [
    P(S.rect(32, 54, 22, 6, 2), WOOD),
    P(S.poly([[14, 36], [46, 36], [52, 30], [52, 42], [40, 44], [40, 50], [22, 50], [22, 44], [14, 42]]), STEEL_D),
    P(S.line(20, 26, 44, 8, 5), WOOD),
    P(S.poly([[38, 4], [52, 16], [46, 22], [32, 10]]), STEEL),
  ],
  port: () => [
    P(S.poly([[8, 42], [56, 42], [48, 56], [16, 56]]), WOOD),
    P(S.line(32, 44, 32, 6, 3.5), WOOD),
    P(S.poly([[34, 10], [54, 34], [34, 36]]), WHITE),
    P(S.poly([[30, 14], [14, 36], [30, 36]]), RED),
    D(S.line(12, 48, 52, 48, 2), '#5a3a22'),
  ],
  roads: () => [
    P(S.poly([[24, 6], [40, 6], [58, 60], [6, 60]]), STONE),
    D(S.line(32, 8, 32, 60, 1.6), STONE_D),
    ...[16, 27, 39, 51].map((y) => D(S.line(4, y, 60, y, 1.6), STONE_D)),
    D(S.line(22, 16, 22, 27, 1.6), STONE_D), D(S.line(43, 27, 43, 39, 1.6), STONE_D), D(S.line(18, 39, 18, 51, 1.6), STONE_D),
  ],
  aqueduct: () => [
    P(S.sub(S.rect(32, 36, 28, 22), S.union(S.rect(18, 50, 7, 14, 7), S.rect(46, 50, 7, 14, 7))), STONE),
    P(S.rect(32, 13, 29, 4), BLUE),
    D(S.line(6, 24, 58, 24, 1.8), STONE_D),
    D(S.line(32, 24, 32, 58, 1.8), STONE_D),
  ],
  theatre: () => [
    P(S.inter(S.circle(32, 44, 28), S.rect(32, 28, 30, 18)), STONE),
    D(S.arc(32, 44, 21, 2, Math.PI, Math.PI * 2), STONE_D),
    D(S.arc(32, 44, 14, 2, Math.PI, Math.PI * 2), STONE_D),
    D(S.inter(S.circle(32, 44, 9), S.rect(32, 40, 10, 6)), RED),
    P(S.rect(32, 52, 28, 5, 1), WOOD),
  ],
  academy: () => [
    P(S.poly([[6, 18], [32, 24], [32, 56], [6, 50]]), PAPER),
    P(S.poly([[58, 18], [32, 24], [32, 56], [58, 50]]), '#e2d2a6'),
    ...[28, 36, 44].flatMap((y) => [D(S.line(12, y, 27, y + 3, 2), '#8c7a5a'), D(S.line(37, y + 3, 52, y, 2), '#8c7a5a')]),
    P(S.line(46, 34, 58, 6, 3), GOLD),
  ],
  temple_jupiter: () => templeWith(GOLD, [P(S.poly([[36, 26], [24, 44], [31, 44], [26, 60], [42, 40], [34, 40], [40, 26]]), '#ffd84f')]),
  temple_mars: () => templeWith(RED, [P(S.line(32, 62, 32, 34, 3.5), WOOD), P(S.poly([[32, 22], [39, 36], [25, 36]]), STEEL)]),
  temple_ceres: () => templeWith(GREEN, [P(S.line(32, 62, 32, 36, 3), WHEAT), ...[0, 1, 2].flatMap((i) => [P(S.ellipse(27, 38 + i * 7, 4, 3), WHEAT), P(S.ellipse(37, 38 + i * 7, 4, 3), WHEAT)]), P(S.ellipse(32, 32, 3.5, 5), WHEAT)]),
  temple_mercury: () => templeWith(BRONZE, [P(S.circle(32, 46, 12), GOLD), D(S.ring(32, 46, 7, 2.4), GOLD_D)]),
  temple_minerva: () => templeWith(BLUE, [P(S.ellipse(32, 46, 10, 13), '#a98b62'), D(S.circle(28, 42, 3.4), WHITE), D(S.circle(36, 42, 3.4), WHITE), D(S.circle(28, 42, 1.5), '#1e140c'), D(S.circle(36, 42, 1.5), '#1e140c'), D(S.poly([[30, 47], [34, 47], [32, 52]]), GOLD)]),
  law: () => [
    P(S.rect(32, 34, 3, 24, 1), WOOD),
    P(S.rect(32, 57, 14, 4, 2), WOOD),
    P(S.line(12, 16, 52, 16, 4), GOLD),
    P(S.circle(32, 11, 5), GOLD),
    ...[14, 50].flatMap((x) => [P(S.line(x, 16, x - 8, 38, 1.8), GOLD_D), P(S.line(x, 16, x + 8, 38, 1.8), GOLD_D), P(S.poly([[x - 11, 37], [x + 11, 37], [x + 6, 45], [x - 6, 45]]), GOLD)]),
  ],
  reform: () => [
    P(S.rect(32, 34, 20, 24, 8), STONE),
    ...[24, 32, 40, 48].map((y) => D(S.line(20, y, 44, y, 2.4), STONE_D)),
    P(S.line(40, 60, 58, 34, 4), WOOD),
    P(S.poly([[54, 38], [60, 28], [62, 34]]), STEEL),
  ],
  realm: () => [
    P(S.rect(32, 58, 18, 4, 1), STONE), P(S.rect(32, 40, 8, 16), WHITE), P(S.rect(32, 23, 13, 3), STONE),
    D(S.line(28, 28, 28, 54, 1.5), STONE_D), D(S.line(32, 28, 32, 54, 1.5), STONE_D), D(S.line(36, 28, 36, 54, 1.5), STONE_D),
    P(S.poly([[32, 20], [8, 6], [22, 6], [32, 10], [42, 6], [56, 6]]), GOLD), P(S.circle(32, 8, 4.5), GOLD),
  ],
  piety: () => [
    P(S.poly([[32, 4], [44, 22], [40, 34], [24, 34], [20, 22]]), '#e2552e'),
    D(S.poly([[32, 14], [38, 25], [35, 34], [29, 34], [26, 25]]), '#f6c344'),
    P(S.rect(32, 38, 18, 4, 1), STONE), P(S.rect(32, 48, 11, 8), WHITE), P(S.rect(32, 58, 18, 4, 1), STONE),
  ],
  prosperity: () => [
    P(S.poly([[22, 8], [42, 8], [40, 18], [52, 32], [44, 52], [36, 60], [28, 60], [20, 52], [12, 32], [24, 18]]), BRONZE),
    P(S.arc(16, 24, 9, 3.5, Math.PI * 0.5, Math.PI * 1.6), BRONZE), P(S.arc(48, 24, 9, 3.5, -Math.PI * 0.6, Math.PI * 0.5), BRONZE),
    D(S.line(12, 34, 52, 34, 3), '#3a2414'), D(S.line(16, 42, 48, 42, 2), GOLD),
  ],
  tax: () => [
    P(S.poly([[24, 18], [40, 18], [54, 42], [50, 58], [14, 58], [10, 42]]), WOOD), P(S.rect(32, 16, 10, 3.5, 1), GOLD_D),
    P(S.poly([[22, 14], [18, 4], [32, 9], [46, 4], [42, 14]]), WOOD), D(S.circle(32, 42, 9), GOLD), D(S.ring(32, 42, 5, 2), GOLD_D),
  ],
  gold: () => [P(S.circle(32, 34, 22), GOLD), D(S.ring(32, 34, 15, 3), GOLD_D), D(S.rect(32, 34, 3, 9, 1), GOLD_D)],
  grain: () => [
    P(S.line(32, 58, 32, 20, 4), WHEAT),
    P(S.line(32, 58, 20, 26, 3.5), WHEAT),
    P(S.line(32, 58, 44, 26, 3.5), WHEAT),
    ...[0, 1, 2].map((i) => P(S.ellipse(32, 14 + i * 9, 5, 6), WHEAT)),
    ...[0, 1].map((i) => P(S.ellipse(19, 22 + i * 8, 4.5, 5.5), WHEAT)),
    ...[0, 1].map((i) => P(S.ellipse(45, 22 + i * 8, 4.5, 5.5), WHEAT)),
    P(S.rect(32, 46, 12, 3, 1.5), GOLD_D),
  ],
  recruits: () => [
    P(S.poly([[10, 40], [14, 22], [24, 12], [40, 12], [50, 22], [54, 40], [44, 40], [44, 54], [20, 54], [20, 40]]), BRONZE),
    D(S.rect(32, 40, 9, 9, 2), '#3a2414'),
    P(S.poly([[28, 12], [32, 2], [36, 12]]), RED),
    D(S.line(12, 32, 52, 32, 3), '#8a5228'),
  ],
  influence: () => [
    P(S.rect(32, 32, 18, 22, 2), PAPER),
    P(S.ellipse(32, 10, 22, 5), '#d9c79b'),
    P(S.ellipse(32, 54, 22, 5), '#d9c79b'),
    D(S.line(22, 24, 42, 24, 2.4), '#8c7a5a'),
    D(S.line(22, 32, 42, 32, 2.4), '#8c7a5a'),
    D(S.line(22, 40, 36, 40, 2.4), '#8c7a5a'),
  ],
  glory: () => {
    const leaves = [];
    for (let i = 0; i < 6; i++) {
      const a = Math.PI * (0.62 + i * 0.13);
      leaves.push(P(S.ellipse(32 + Math.cos(a) * 20, 34 + Math.sin(a) * 20 * -1 + 0, 5, 3.4), GREEN));
      leaves.push(P(S.ellipse(32 - Math.cos(a) * 20, 34 + Math.sin(a) * 20 * -1, 5, 3.4), GREEN));
    }
    return [P(S.arc(32, 32, 20, 3, 0.15 * Math.PI, 0.85 * Math.PI), GOLD_D), ...leaves, P(S.circle(32, 54, 4), RED)];
  },
  capital: () => [
    P(S.poly([[10, 50], [8, 18], [20, 32], [32, 12], [44, 32], [56, 18], [54, 50]]), GOLD),
    P(S.rect(32, 52, 22, 5, 2), GOLD_D),
    D(S.circle(32, 38, 4), RED),
    D(S.circle(18, 42, 3), BLUE),
    D(S.circle(46, 42, 3), BLUE),
  ],
  fort: () => [
    P(S.rect(32, 38, 15, 20, 1), STONE),
    P(S.union(S.rect(20, 16, 4, 5), S.rect(32, 16, 4, 5), S.rect(44, 16, 4, 5)), STONE),
    D(S.union(S.rect(32, 50, 5, 8, 4)), '#3a2e24'),
    D(S.line(18, 30, 46, 30, 1.6), STONE_D),
    D(S.line(18, 40, 46, 40, 1.6), STONE_D),
  ],
  walls: () => [
    P(S.rect(32, 42, 26, 14, 1), STONE),
    P(S.union(...[0, 1, 2, 3, 4].map((i) => S.rect(10 + i * 11, 24, 4, 5))), STONE),
    D(S.line(8, 42, 56, 42, 1.6), STONE_D),
    D(S.union(S.line(20, 30, 20, 42, 1.6), S.line(44, 30, 44, 42, 1.6), S.line(32, 42, 32, 56, 1.6)), STONE_D),
  ],
  siege: () => [
    P(S.poly([[32, 4], [46, 26], [42, 44], [32, 54], [22, 44], [18, 26]]), '#e2552e'),
    D(S.poly([[32, 20], [40, 34], [36, 46], [32, 50], [28, 46], [24, 34]]), '#f6c344'),
    P(S.rect(32, 58, 18, 3, 1.5), WOOD),
  ],
  famine: () => [
    P(S.inter(S.circle(32, 26, 26), S.rect(32, 40, 26, 14)), '#a7835a'),
    D(S.line(14, 34, 50, 34, 2), '#6f5434'),
    P(S.rect(32, 56, 10, 3, 1.5), '#6f5434'),
    D(S.poly([[34, 28], [30, 40], [36, 46]]), '#3a2a1a'),
  ],
  occupied: () => [
    P(S.line(16, 60, 16, 6, 4), WOOD),
    P(S.poly([[18, 8], [54, 14], [44, 22], [54, 30], [18, 30]]), '#d9792e'),
  ],
  war: () => [
    P(S.line(12, 12, 50, 50, 6), STEEL),
    P(S.line(52, 12, 14, 50, 6), STEEL),
    P(S.line(40, 52, 52, 40, 4), BRONZE),
    P(S.line(24, 52, 12, 40, 4), BRONZE),
    P(S.circle(54, 54, 4), BRONZE),
    P(S.circle(10, 54, 4), BRONZE),
  ],
  peace: () => [
    P(S.arc(36, 46, 30, 3.5, Math.PI * 1.05, Math.PI * 1.45), WOOD),
    ...[[14, 36, 0.6], [20, 26, -0.4], [28, 20, 0.7], [36, 16, -0.3], [12, 46, -0.6]].map(([x, y]) => P(S.ellipse(x, y, 6, 3.2), GREEN)),
    P(S.circle(24, 38, 3.4), '#3f5a2a'),
  ],
  alliance: () => [P(S.ring(24, 32, 12, 6), GOLD), P(S.ring(40, 32, 12, 6), GOLD), D(S.ring(24, 32, 12, 1.4), GOLD_D)],
  trade: () => [
    P(S.ellipse(32, 46, 18, 6), GOLD),
    P(S.rect(32, 40, 18, 6), GOLD),
    P(S.ellipse(32, 34, 18, 6), GOLD),
    P(S.ellipse(26, 22, 14, 5), GOLD),
    P(S.rect(26, 18, 14, 4), GOLD),
    P(S.ellipse(26, 14, 14, 5), GOLD),
    D(S.ellipse(32, 34, 12, 3), GOLD_D),
    D(S.ellipse(26, 14, 9, 2.5), GOLD_D),
  ],
  embassy: () => [
    P(S.rect(32, 30, 20, 16, 2), PAPER),
    D(S.line(18, 24, 46, 24, 2.2), '#8c7a5a'),
    D(S.line(18, 31, 40, 31, 2.2), '#8c7a5a'),
    P(S.circle(42, 46, 9), RED),
    P(S.poly([[36, 52], [34, 62], [40, 56]]), RED),
    P(S.poly([[48, 52], [50, 62], [44, 56]]), RED),
  ],
  claim: () => [
    P(S.line(20, 60, 20, 6, 4), WOOD),
    P(S.poly([[22, 8], [52, 18], [22, 28]]), RED),
    P(S.ellipse(20, 58, 12, 4), '#7f6a4a'),
  ],
  farm: () => [
    P(S.poly([[8, 30], [32, 10], [56, 30]]), RED),
    P(S.rect(32, 44, 20, 14, 1), '#d8b57a'),
    D(S.rect(32, 48, 6, 10, 1), '#5a3a22'),
    D(S.line(14, 36, 50, 36, 1.4), '#a8844a'),
  ],
  market: () => [
    P(S.ellipse(32, 38, 15, 18), '#c8693a'),
    P(S.rect(32, 14, 6, 8, 1), '#c8693a'),
    P(S.ellipse(32, 7, 10, 3), '#c8693a'),
    P(S.arc(32, 22, 16, 3.5, Math.PI * 0.95, Math.PI * 1.45), '#c8693a'),
    P(S.arc(32, 22, 16, 3.5, Math.PI * 1.55, Math.PI * 2.05), '#c8693a'),
    D(S.line(18, 36, 46, 36, 3), '#3a2414'),
    D(S.line(20, 44, 44, 44, 2), '#3a2414'),
  ],
  barracks: () => [
    P(S.line(14, 58, 44, 6, 3.4), WOOD),
    P(S.poly([[42, 2], [50, 4], [46, 12]]), STEEL),
    P(S.poly([[18, 18], [50, 18], [48, 40], [34, 56], [20, 40]]), RED),
    D(S.poly([[34, 22], [44, 22], [43, 38], [34, 50]]), '#8a2a1f'),
    D(S.circle(34, 34, 4), GOLD),
  ],
  temple: () => [
    P(S.poly([[6, 22], [32, 6], [58, 22]]), WHITE),
    P(S.rect(32, 24, 26, 3), WHITE),
    P(S.union(...[0, 1, 2, 3].map((i) => S.rect(14 + i * 12, 40, 3.4, 13))), WHITE),
    P(S.rect(32, 56, 28, 4, 1), WHITE),
    D(S.circle(32, 16, 2.6), GOLD),
  ],
  militia: () => [
    P(S.line(16, 56, 44, 14, 6), WOOD),
    P(S.ellipse(46, 12, 9, 7), '#7a4a26'),
    D(S.circle(44, 10, 2), '#3a2414'),
    D(S.circle(50, 14, 2), '#3a2414'),
  ],
  spearmen: () => [
    P(S.line(14, 58, 48, 12, 4), WOOD),
    P(S.poly([[44, 14], [58, 2], [52, 20]]), STEEL),
    D(S.line(48, 12, 55, 5, 1.4), STEEL_D),
    P(S.ellipse(22, 38, 12, 16), RED),
    D(S.circle(22, 38, 4), GOLD),
  ],
  swordsmen: () => [
    P(S.poly([[30, 8], [34, 2], [38, 8], [37, 40], [31, 40]]), STEEL),
    D(S.line(34, 6, 34, 38, 1.4), STEEL_D),
    P(S.rect(34, 42, 12, 3, 1.5), GOLD),
    P(S.rect(34, 51, 3.2, 7, 1), WOOD),
    P(S.circle(34, 60, 3.4), GOLD),
  ],
  heavy_infantry: () => [
    P(S.rect(32, 32, 17, 26, 6), RED),
    D(S.rect(32, 32, 12, 21, 4), '#9a2f22'),
    P(S.circle(32, 32, 6), GOLD),
    D(S.line(32, 8, 32, 25, 2), GOLD),
    D(S.line(32, 39, 32, 56, 2), GOLD),
  ],
  slingers: () => [
    P(S.arc(30, 22, 16, 3, Math.PI * 0.2, Math.PI * 1.0), '#8a6a42'),
    P(S.line(46, 28, 54, 58, 3), '#8a6a42'),
    P(S.line(14, 22, 20, 58, 3), '#8a6a42'),
    P(S.circle(30, 40, 8), '#9c9284'),
    D(S.circle(28, 38, 3), '#c8c0b2'),
  ],
  archers: () => [
    P(S.arc(18, 32, 26, 4, -Math.PI * 0.38, Math.PI * 0.38), WOOD),
    P(S.line(28, 8, 28, 56, 1.6), WHITE),
    P(S.line(6, 32, 54, 32, 2.6), WOOD),
    P(S.poly([[52, 26], [62, 32], [52, 38]]), STEEL),
    P(S.poly([[6, 32], [0, 26], [10, 28]]), RED),
    P(S.poly([[6, 32], [0, 38], [10, 36]]), RED),
  ],
  light_cavalry: () => horseHead(false),
  shock_cavalry: () => horseHead(true),
  // troops of the big campaign
  light_infantry: () => [P(S.line(12, 60, 50, 8, 3), WOOD), P(S.poly([[46, 10], [54, 2], [53, 14]]), STEEL), P(S.circle(28, 38, 14), GREEN), D(S.circle(28, 38, 10), '#6f8f4a'), D(S.circle(28, 38, 3.4), GOLD)],
  pikemen: () => [...[14, 26, 38].map((x) => P(S.line(x, 62, x + 14, 6, 2.6), WOOD)), ...[28, 40, 52].map((x) => P(S.poly([[x - 3, 9], [x + 1, 0], [x + 3, 10]]), STEEL)), P(S.circle(24, 44, 13), BRONZE), D(S.circle(24, 44, 8.5), GOLD), D(S.circle(24, 44, 3), BRONZE)],
  javelineers: () => [P(S.line(10, 56, 48, 10, 2.8), WOOD), P(S.line(22, 60, 58, 18, 2.8), WOOD), P(S.poly([[45, 12], [52, 4], [51, 15]]), STEEL), P(S.poly([[55, 20], [62, 12], [61, 23]]), STEEL), P(S.sub(S.circle(24, 40, 14), S.circle(18, 28, 9)), '#b06a34')],
  horse_archers: () => [...horseHead(false), P(S.arc(16, 24, 17, 3.4, -0.4 * Math.PI, 0.4 * Math.PI), RED), P(S.line(21, 8, 21, 40, 1.4), WHITE)],
  war_elephants: () => [
    P(S.ellipse(34, 26, 19, 18), '#8d8f94'),
    P(S.union(S.line(18, 32, 12, 46, 9), S.line(12, 46, 16, 58, 6)), '#8d8f94'),
    P(S.line(24, 40, 8, 38, 3.4), WHITE),
    D(S.ellipse(42, 27, 9, 13), '#74767c'),
    D(S.circle(24, 24, 2.2), '#1e1a18'),
    P(S.rect(40, 6, 12, 5, 1), RED),
  ],
  chariots: () => [P(S.poly([[10, 18], [40, 14], [44, 36], [14, 38]]), RED), D(S.line(13, 24, 41, 21, 2), GOLD), P(S.line(40, 34, 62, 28, 3.4), WOOD), P(S.ring(26, 46, 13, 4), BRONZE), P(S.union(S.line(26, 34, 26, 58, 2), S.line(14, 46, 38, 46, 2)), BRONZE), P(S.circle(26, 46, 3.4), GOLD)],
  war_dogs: () => [
    P(S.poly([[8, 58], [12, 30], [20, 16], [18, 4], [30, 14], [42, 18], [58, 28], [56, 36], [42, 38], [38, 58]]), '#5c4a3a'),
    D(S.poly([[40, 32], [56, 31], [55, 35], [42, 37]]), WHITE),
    D(S.circle(34, 23, 2.4), '#f0c040'),
    D(S.line(14, 46, 38, 48, 5), RED),
  ],
  bodyguard: () => [P(S.line(50, 60, 50, 8, 3.4), WOOD), P(S.poly([[46, 10], [50, 0], [54, 10]]), GOLD), P(S.ellipse(28, 34, 20, 25), '#4b3a78'), D(S.ring(28, 34, 13, 2.4), GOLD), D(S.poly([[28, 22], [32, 31], [41, 31], [34, 37], [37, 46], [28, 40], [19, 46], [22, 37], [15, 31], [24, 31]]), GOLD)],
  engineers: () => [P(S.line(14, 58, 42, 20, 5), WOOD), P(S.poly([[30, 12], [44, 4], [58, 22], [48, 30]]), STEEL), P(S.ring(20, 22, 10, 5), BRONZE), ...[0, 1, 2, 3, 4, 5].map((i) => P(S.circle(20 + Math.cos(i * 1.047) * 13, 22 + Math.sin(i * 1.047) * 13, 2.6), BRONZE))],
  ballista: () => [P(S.poly([[24, 40], [40, 40], [50, 60], [14, 60]]), WOOD), P(S.arc(32, 34, 25, 4.4, -0.88 * Math.PI, -0.12 * Math.PI), WOOD), P(S.line(9, 26, 55, 26, 1.6), WHITE), P(S.line(32, 48, 32, 8, 3.6), STEEL), P(S.poly([[27, 12], [32, 0], [37, 12]]), STEEL)],
  hastati: () => [P(S.line(8, 58, 52, 8, 2.8), WOOD), P(S.poly([[48, 10], [58, 2], [54, 14]]), STEEL), P(S.rect(34, 38, 13, 20, 7), RED), D(S.ellipse(34, 38, 4, 5), GOLD), D(S.line(34, 21, 34, 55, 1.8), GOLD)],
  principes: () => [P(S.rect(28, 32, 15, 24, 7), '#8f2a20'), D(S.ellipse(28, 32, 5, 6), GOLD), D(S.line(28, 11, 28, 53, 2), GOLD), P(S.line(52, 52, 52, 12, 5), STEEL), P(S.poly([[48.5, 14], [52, 3], [55.5, 14]]), STEEL), P(S.rect(52, 50, 8, 2.6, 1), GOLD), P(S.circle(52, 59, 3), GOLD)],
  triarii: () => [P(S.line(52, 62, 52, 8, 3.4), WOOD), P(S.poly([[47, 12], [52, 0], [57, 12]]), STEEL), P(S.rect(28, 34, 16, 25, 8), GOLD_D), D(S.rect(28, 34, 11, 20, 6), RED), D(S.ellipse(28, 34, 5, 6), GOLD), P(S.union(S.line(20, 4, 24, 14, 3), S.line(28, 2, 28, 14, 3), S.line(36, 4, 32, 14, 3)), WHITE)],
  velites: () => [P(S.line(10, 58, 46, 8, 2.6), WOOD), P(S.line(24, 60, 58, 14, 2.6), WOOD), P(S.poly([[43, 10], [50, 2], [49, 13]]), STEEL), P(S.poly([[55, 16], [62, 8], [61, 19]]), STEEL), P(S.circle(26, 40, 14), RED), D(S.ring(26, 40, 9, 2), WHITE), D(S.circle(26, 40, 3.4), GOLD)],
  samnite_warriors: () => [P(S.poly([[12, 8], [44, 8], [40, 46], [28, 60], [16, 46]]), BLUE), D(S.line(28, 12, 28, 54, 2), WHITE), D(S.line(15, 26, 41, 26, 2), WHITE), P(S.line(54, 54, 54, 14, 5), STEEL), P(S.rect(54, 50, 7, 2.4, 1), GOLD), P(S.poly([[50.5, 16], [54, 5], [57.5, 16]]), STEEL)],
  mountain_infantry: () => [P(S.poly([[2, 58], [22, 22], [32, 38], [42, 26], [62, 58]]), '#8a8476'), D(S.poly([[22, 24], [29, 36], [22, 34], [16, 37]]), WHITE), P(S.line(18, 60, 52, 8, 3.2), WOOD), P(S.poly([[48, 10], [57, 1], [55, 14]]), STEEL)],
  hoplites: () => [P(S.line(56, 62, 44, 4, 3.2), WOOD), P(S.poly([[40, 8], [43, 0], [49, 7]]), STEEL), P(S.circle(28, 36, 21), BRONZE), D(S.circle(28, 36, 16.5), '#24496e'), D(S.union(S.line(28, 24, 18, 48, 4), S.line(28, 24, 38, 48, 4)), GOLD)],
  peltasts: () => [P(S.line(12, 60, 54, 10, 2.8), WOOD), P(S.poly([[50, 12], [60, 3], [57, 16]]), STEEL), P(S.sub(S.circle(28, 38, 17), S.circle(28, 20, 9)), '#c78a3a'), D(S.circle(22, 40, 2.6), RED), D(S.circle(34, 40, 2.6), RED), D(S.arc(28, 42, 6, 2, 0.15 * Math.PI, 0.85 * Math.PI), RED)],
  gaesatae: () => [P(S.ellipse(24, 34, 14, 26), GREEN), D(S.line(24, 10, 24, 58, 2.4), GOLD), D(S.ellipse(24, 34, 4, 9), GOLD), P(S.line(50, 50, 50, 8, 6), STEEL), P(S.poly([[46, 10], [50, 1], [54, 10]]), STEEL), P(S.rect(50, 48, 8, 2.4, 1), GOLD), P(S.circle(50, 58, 3.2), GOLD)],
  noble_cavalry: () => [...horseHead(true), D(S.line(24, 34, 42, 30, 3), GOLD), D(S.line(30, 20, 26, 42, 2.4), GOLD)],
  cretan_archers: () => [P(S.arc(16, 32, 27, 5, -0.4 * Math.PI, 0.4 * Math.PI), BRONZE), P(S.line(25, 8, 25, 56, 1.6), WHITE), P(S.line(6, 28, 54, 24, 2.4), WOOD), P(S.line(6, 36, 54, 40, 2.4), WOOD), P(S.poly([[51, 18], [62, 23], [52, 30]]), STEEL), P(S.poly([[52, 34], [62, 41], [51, 46]]), STEEL)],
  balearic_slingers: () => [P(S.arc(32, 20, 17, 3, 0.1 * Math.PI, 0.9 * Math.PI), RED), P(S.line(16, 20, 10, 58, 2.6), RED), P(S.line(48, 20, 56, 56, 2.6), RED), P(S.circle(32, 40, 9), '#b9b4aa'), P(S.circle(24, 56, 5), '#9c9284'), P(S.circle(38, 57, 4.4), '#9c9284')],
  numidian_cavalry: () => [P(S.line(4, 44, 56, 6, 2.6), WOOD), P(S.poly([[52, 6], [62, 1], [58, 12]]), STEEL), ...horseHead(false)],
  iberian_swordsmen: () => [P(S.poly([[20, 4], [34, 12], [40, 26], [38, 42], [31, 42], [32, 28], [24, 16]]), STEEL), P(S.rect(35, 45, 9, 3, 1.5), GOLD), P(S.line(35, 48, 32, 60, 5), WOOD), P(S.circle(18, 44, 12), '#b5533c'), D(S.circle(18, 44, 4), GOLD)],
  scythian_archers: () => [...horseHead(false), P(S.union(S.arc(18, 17, 10, 3.4, -0.6 * Math.PI, 0.4 * Math.PI), S.arc(18, 37, 10, 3.4, -0.4 * Math.PI, 0.6 * Math.PI)), GOLD), P(S.line(14, 6, 14, 48, 1.4), WHITE)],
  march: () => [P(S.poly([[6, 24], [38, 24], [38, 10], [60, 32], [38, 54], [38, 40], [6, 40]]), '#e0c070')],
  supplied: () => [P(S.ellipse(32, 38, 22, 16), '#c9a467'), D(S.ellipse(32, 30, 18, 6), '#e5c88a'), P(S.rect(32, 20, 8, 6, 2), '#a8844a')],
  hourglass: () => [
    P(S.rect(32, 8, 18, 3, 1.5), WOOD),
    P(S.rect(32, 56, 18, 3, 1.5), WOOD),
    P(S.poly([[18, 12], [46, 12], [34, 32], [46, 52], [18, 52], [30, 32]]), '#d6e4ea'),
    D(S.poly([[24, 52], [40, 52], [32, 42]]), WHEAT),
    D(S.poly([[24, 18], [40, 18], [32, 28]]), WHEAT),
  ],
  check: () => [P(S.union(S.line(12, 34, 26, 48, 8), S.line(26, 48, 52, 16, 8)), '#5d9a3e')],
  cross: () => [P(S.union(S.line(16, 16, 48, 48, 8), S.line(48, 16, 16, 48, 8)), RED)],
  save: () => [
    P(S.rect(32, 32, 24, 24, 3), '#4f6f9a'),
    P(S.rect(32, 18, 14, 9, 1), '#d8dde3'),
    P(S.rect(32, 44, 16, 9, 1), '#f0ede6'),
  ],
  menu: () => [P(S.union(S.rect(32, 16, 22, 4, 2), S.rect(32, 32, 22, 4, 2), S.rect(32, 48, 22, 4, 2)), '#e8dcc0')],
  tutorial: () => [
    P(S.rect(32, 34, 17, 20, 2), '#efe0b8'),
    P(S.rect(32, 13, 22, 5, 5), '#d9bd82'),
    P(S.rect(32, 55, 22, 5, 5), '#d9bd82'),
    ...[25, 32, 39, 46].map((y, i) => D(S.rect(i === 3 ? 27 : 32, y, i === 3 ? 7 : 12, 1.4, 1), '#8a5a30')),
  ],
  globe: () => [
    P(S.circle(32, 32, 24), '#5f8fb8'),
    D(S.ellipse(32, 32, 10, 24), '#3f6a90'),
    D(S.line(8, 32, 56, 32, 2), '#3f6a90'),
    D(S.ellipse(26, 24, 8, 6), '#7fae5c'),
    D(S.ellipse(42, 40, 7, 8), '#7fae5c'),
  ],
  battle: () => [
    P(S.poly([[32, 4], [54, 12], [52, 34], [32, 60], [12, 34], [10, 12]]), '#7e8ea0'),
    D(S.poly([[32, 10], [48, 16], [46, 33], [32, 52]]), '#5c6b7c'),
    P(S.line(18, 20, 46, 48, 4), STEEL),
    P(S.line(46, 20, 18, 48, 4), STEEL),
  ],
};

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
// Army token on the map: a hanging standard with a dark foot for the number of men.
const TOKEN = S.rect(24, 28, 21, 25, 2);
UI.token = () => {
  const img = new Img(48, 60);
  img.paint(cov1(TOKEN), (x, y) => mix([255, 255, 255], [176, 176, 176], y / 60));
  return img;
};
UI.token_rim = () => {
  const img = new Img(48, 60);
  img.paint(cov1(S.rect(24, 3.5, 23, 2.2, 1.5)), hex('#e2b56a'));
  img.paint(cov1(S.rect(24, 45, 20, 8.5, 1)), [16, 10, 6], 0.92);
  img.paint(cov1((x, y) => Math.abs(TOKEN(x, y)) - 1.4), (x, y) => mix(hex('#f0cd88'), hex('#8a6430'), y / 60));
  img.paint(cov1((x, y) => Math.abs(TOKEN(x, y) - 2.2) - 0.8), [18, 10, 6]);
  return img;
};
// Battle banner: the round head bears the arms, the pointed cloth the kind of troops.
const BANNER = S.union(S.poly([[7, 24], [57, 24], [57, 72], [32, 90], [7, 72]]), S.circle(32, 21, 17));
UI.banner = () => {
  const img = new Img(64, 96);
  img.paint(cov1(BANNER), (x, y) => mix([255, 255, 255], [170, 170, 170], y / 96));
  return img;
};
UI.banner_rim = () => {
  const img = new Img(64, 96);
  img.paint(cov1((x, y) => Math.abs(BANNER(x, y) - 1.2) - 1.8), [250, 246, 236]);
  img.paint(cov1((x, y) => Math.abs(BANNER(x, y) - 3.6) - 0.8), [20, 14, 10], 0.9);
  return img;
};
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
  img.paint(cov1(S.circle(470, 150, 46)), [255, 236, 190], 0.85);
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
// Coastlines as [longitude, latitude], traced coarsely by hand; only the first one is playable land.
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
    fat: 9, relax: 14, ui: 0.78,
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
  // the short campaign: Latium, Campania and Samnium between the two seas
  italy: {
    lon: [[11.75, 0], [16.35, 880]],
    lat: [[39.8, 648], [43.2, 0]],
    ox: 346, oy: 8,
    rivers: [[[12.35, 43.2], [12.35, 42.75], [12.65, 42.35], [12.5, 41.95], [12.25, 41.72]], [[14.35, 41.45], [14.3, 41.2], [13.95, 41.03]], [[15.3, 41.0], [15.8, 41.2], [16.2, 41.35]]],
    fat: 6, relax: 0, ui: 1,
    lanes: [
      [[90, 200], [230, 260], [420, 380], [600, 470], [760, 560], [860, 620], [600, 600], [330, 540], [210, 380]],
      [[860, 40], [960, 140], [1130, 180], [1230, 190], [1240, 90], [1050, 60]],
    ],
    playable: (lon, lat) => Math.min((lat - 40.45) * 190, (15.95 - lon) * 190, (42.62 - lat) * 190),
    sites: {
      roma: [12.72, 42.12], ostia: [12.75, 41.55], tibur: [13.45, 42.1], capua: [13.95, 41.35], beneventum: [14.85, 40.95],
      bovianum: [14.4, 41.62], aesernia: [14.5, 42.15], luceria: [15.4, 41.45],
    },
  },
};

const TERRAIN_INK = hex('#5e4a32');

// Signed distance to a polygon in pixels, positive inside.
function polyDist(poly, x, y) {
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
  const W = MAP_W, H = MAP_H;
  const project = ([lon, lat]) => [lerpKnots(L.lon, lon) + L.ox, lerpKnots(L.lat, lat) + L.oy];
  const invert = (knots) => knots.map(([v, p]) => [p, v]).sort((p, q) => p[0] - q[0]);
  const lonOf = invert(L.lon), latOf = invert(L.lat);
  const polys = Object.values(COAST).map((c) => c.map(project));
  // land = signed distance to any coast; play = signed distance to the part divided into provinces
  const land = new Float32Array(W * H), play = new Float32Array(W * H);
  for (let y = 0; y < H; y++) {
    for (let x = 0; x < W; x++) {
      const k = y * W + x;
      const fx = x - L.ox, fy = y - L.oy;
      const rough = (fbm(fx * 0.045, fy * 0.045, 77, 4) - 0.5) * 16 + L.fat;
      const main = polyDist(polys[0], x + 0.5, y + 0.5) + rough;
      let any = main;
      for (let i = 1; i < polys.length; i++) any = Math.max(any, polyDist(polys[i], x + 0.5, y + 0.5) + rough - L.fat);
      land[k] = any;
      const wobble = (fbm(fx * 0.03, fy * 0.03, 78, 3) - 0.5) * 36;
      const inFrame = fx >= 0 && fy >= 0 && fx < FRAME_W && fy < FRAME_H;
      const side = fx - 19;  // the western limit of the provinces is as uneven as the other ones
      play[k] = inFrame ? Math.min(main, Math.min(side, L.playable(lerpKnots(lonOf, fx), lerpKnots(latOf, fy))) + wobble) : -1;
    }
  }
  const start = provs.map((p) => {
    if (!L.sites[p.key]) throw new Error(`${name}: no map site for ${p.key}`);
    return project(L.sites[p.key]);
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
  const img = new Img(W, H);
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
      const high = Math.abs(fbm(x * 0.0085, y * 0.0085, 91, 3) - 0.5) < 0.075;
      const wood = !high && fbm(x * 0.016, y * 0.016, 92, 3) > 0.56;
      if (!closed && !high && !wood) continue;
      if (spots.some((q) => Math.hypot(q[0] - x, (q[1] - y) * 1.5) < (closed ? 14 : high ? 21 : 9))) continue;
      spots.push([x, y]);
      relief.push(closed || high ? ['peak', x, y, closed ? 10 : 11 + dec() * 7] : ['tree', x, y, 4 + dec() * 1.6]);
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
      relief.push(mountainous ? ['peak', x, y, 9 + dec() * 5] : hilly ? ['peak', x, y, 6 + dec() * 2.5] : ['tree', x, y, 3.6 + dec() * 1.4]);
    }
  }
  relief.sort((p, q) => p[2] - q[2]);

  // roads between neighbours (dashed), drawn before borders
  const edges = [];
  for (let i = 0; i < n; i++) {
    for (const nb of provs[i].neighbors || []) {
      const j = key2id.get(nb);
      if (j === undefined || j < i) continue;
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
  for (const [kind, x, y, size] of relief) (kind === 'peak' ? peak : tree)(x, y, size);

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
    const cx = name === 'italy' ? 150 : 205, cy = H - 150;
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
    let x0 = W, y0 = H, x1 = 0, y1 = 0;
    for (let k = 0; k < W * H; k++) {
      if (owner[k] !== i) continue;
      const x = k % W, y = Math.floor(k / W);
      if (x < x0) x0 = x; if (y < y0) y0 = y; if (x > x1) x1 = x; if (y > y1) y1 = y;
    }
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
  const halfMask = (inside, coverage) => {
    let x0 = W, y0 = H, x1 = -1, y1 = -1;
    for (let k = 0; k < W * H; k++) {
      if (!inside(k)) continue;
      const x = k % W, y = (k / W) | 0;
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
    const m = halfMask((k) => bis[k] < 4 && isProv(k) && nearPair.get(k) === key, (k) => clamp(3.4 - bis[k], 0, 1));
    if (m) borders.push({ ...m, pair: key.split(':').map((v) => Number(v) + 1) });
  }
  const outlines = provs.map((_, i) => halfMask((k) => owner[k] === i && Math.min(bis[k], land[k]) < 6, (k) => clamp(5 - Math.min(bis[k], land[k]), 0, 1)));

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
    return [244, 248, 252, smooth(0, 7, land[k]) * (0.08 + 0.6 * smooth(0.42, 0.9, deep))];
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

  const PICK = 6;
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
      row += top ? String.fromCharCode(65 + top[0] + (top[0] >= 26 ? 6 : 0)) : '.';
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
      mask: { image: `${name}_p${i + 1}`, x: masks[i].x, y: masks[i].y, w: masks[i].w, h: masks[i].h },
    })),
    borders: borders.map((b) => ({ a: b.pair[0], b: b.pair[1], image: `${name}_b${b.pair[0]}_${b.pair[1]}`, x: b.x, y: b.y, w: b.w, h: b.h })),
    snow: `${name}_snow`,
    lanes,
    pick: { cell: PICK, rows: pick },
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
// A soldier seen from above, facing up: a rimmed dot with a small weapon. Colours are baked in,
// because the white rim must stay white.
const SIDE_COLORS = { rome: '#c01f1a', samnium: '#0f4a72', etruria: '#6b3f94', lucania: '#3f7434', tarentum: '#c58416', senones: '#7c4a26', other: '#4a4a78', routed: '#8d8a80' };
function soldier(color, weapon) {
  const img = new Img(20, 28);
  const ink = [34, 28, 22];
  if (weapon === 'spear') img.paint(cov1(S.union(S.line(13.5, 23, 13.5, 4, 1.5), S.poly([[13.5, 0.5], [15.6, 6], [11.4, 6]]))), ink);
  if (weapon === 'sword') img.paint(cov1(S.line(14.5, 14, 16.5, 5, 2)), ink);
  if (weapon === 'bow') img.paint(cov1(S.arc(10, 12, 8.5, 1.5, -0.85 * Math.PI, -0.15 * Math.PI)), ink);
  if (weapon === 'horse') {
    img.paint(cov1((x, y) => S.ellipse(10, 15, 4.6, 11)(x, y) - 1), [250, 248, 240]);
    img.paint(cov1(S.ellipse(10, 15, 4.4, 10.6)), hex('#5b4330'));
    img.paint(cov1(S.ellipse(10, 4.6, 2.4, 3.6)), hex('#4a3524'));
  }
  if (weapon === 'pike') img.paint(cov1(S.union(S.line(13.5, 26, 13.5, 3, 1.3), S.poly([[13.5, 0], [15, 4], [12, 4]]), S.line(6.5, 18, 6.5, 6, 1.1))), ink);
  if (weapon === 'javelin') img.paint(cov1(S.union(S.line(15.5, 19, 15.5, 6, 1.3), S.line(17.6, 20, 17.6, 8, 1.2))), ink);
  if (weapon === 'horsebow') {
    img.paint(cov1((x, y) => S.ellipse(10, 15, 4.6, 11)(x, y) - 1), [250, 248, 240]);
    img.paint(cov1(S.ellipse(10, 15, 4.4, 10.6)), hex('#7a5a3a'));
    img.paint(cov1(S.ellipse(10, 4.6, 2.4, 3.6)), hex('#5e4430'));
    img.paint(cov1(S.arc(12, 11, 7.4, 1.4, -0.7 * Math.PI, 0.05 * Math.PI)), ink);
  }
  if (weapon === 'dog') {
    img.paint(cov1((x, y) => S.union(S.ellipse(10, 16, 3, 7.4), S.ellipse(10, 6.6, 2.4, 3.6))(x, y) - 0.9), [250, 248, 240]);
    img.paint(cov1(S.union(S.ellipse(10, 16, 3, 7.4), S.ellipse(10, 6.6, 2.4, 3.6), S.line(10, 22, 12, 27, 1.2))), hex('#4e4034'));
    img.paint(cov1(S.rect(10, 11, 2.6, 1.2)), hex(color));
    return img;
  }
  img.paint(cov1(S.circle(10, 15.5, 6.4)), weapon === 'guard' ? [240, 190, 80] : [252, 250, 244]);
  img.paint(cov1(S.circle(10, 15.5, 5)), (x, y) => mix(mix(hex(color), [255, 255, 255], 0.14), hex(color), y / 28));
  return img;
}
// Elephants, chariots and engines: bigger than a man, seen from above, facing up.
function beastOfWar(color, kind) {
  const img = new Img(40, 52);
  const rim = [250, 248, 240];
  const paint = (shape, c) => img.paint(cov1(shape), c);
  const rimmed = (shape, c) => { paint((x, y) => shape(x, y) - 1.4, rim); paint(shape, c); };
  if (kind === 'elephant') {
    rimmed(S.union(S.ellipse(20, 30, 11, 17), S.ellipse(20, 13, 7, 8), S.ellipse(11.5, 14, 5, 6), S.ellipse(28.5, 14, 5, 6), S.line(20, 6, 21, 1.5, 3)), hex('#85878c'));
    paint(S.union(S.line(15.5, 8, 14, 2, 1.8), S.line(24.5, 8, 26, 2, 1.8)), [252, 250, 240]);
    paint(S.rect(20, 30, 7, 8, 2), hex('#5a3a22'));
    paint(S.circle(20, 30, 5), hex(color));
  } else if (kind === 'chariot') {
    rimmed(S.union(S.ellipse(14, 14, 4, 11), S.ellipse(26, 14, 4, 11)), hex('#5b4330'));
    paint(S.line(20, 22, 20, 34, 2), hex('#3c2a1a'));
    rimmed(S.rect(20, 39, 9, 7, 2), hex(color));
    paint(S.union(S.rect(8.5, 39, 1.6, 7), S.rect(31.5, 39, 1.6, 7)), hex('#3c2a1a'));
    paint(S.circle(20, 38, 4), [240, 220, 180]);
  } else {
    rimmed(S.union(S.rect(20, 28, 3, 18, 1), S.rect(20, 40, 9, 2.4, 1)), hex('#7a5230'));
    paint(S.arc(20, 26, 15, 3, -0.88 * Math.PI, -0.12 * Math.PI), hex('#4c3018'));
    paint(S.line(6, 20.5, 34, 20.5, 1), rim);
    paint(S.union(S.line(20, 34, 20, 6, 1.8), S.poly([[20, 1], [23, 8], [17, 8]])), [44, 36, 28]);
    paint(S.circle(12, 42, 4), hex(color));
    paint(S.circle(28, 42, 4), hex(color));
  }
  return img;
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
const arrowShaft = () => new Img(6, 24).paint(cov1(S.union(S.line(3, 22, 3, 4, 1.3), S.poly([[3, 0.5], [5, 5], [1, 5]]))), [44, 36, 28]);
const fallen = () => new Img(16, 16).paint(cov1(S.union(S.line(4, 4, 12, 12, 2), S.line(12, 4, 4, 12, 2))), [84, 60, 48], 0.75);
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

function main() {
  const out = { ui: [], battle: [] };
  const preview = [];
  const uiDir = path.join(ASSETS, 'ui');
  for (const [name, fn] of Object.entries(UI)) {
    const img = fn();
    img.save(path.join(uiDir, `${name}.png`));
    out.ui.push(`/assets/ui/${name}.png`);
    preview.push(img);
  }
  for (const [name, fn] of Object.entries(ICONS)) {
    const img = renderIcon(fn());
    img.save(path.join(uiDir, `icon_${name}.png`));
    out.ui.push(`/assets/ui/icon_${name}.png`);
    preview.push(img);
  }
  fs.writeFileSync(path.join(ASSETS, 'ui.atlas'), atlasText(out.ui));

  const bDir = path.join(ASSETS, 'battle');
  const battle = { water: waterTile(), ford: fordTile(), dust: dustPuff(), grains: dustGrains(), arrow_shaft: arrowShaft(), fallen: fallen() };
  for (const [side, color] of Object.entries(SIDE_COLORS)) {
    for (const weapon of ['spear', 'sword', 'bow', 'horse', 'pike', 'javelin', 'horsebow', 'dog', 'guard']) battle[`soldier_${side}_${weapon}`] = soldier(color, weapon);
    for (const kind of ['elephant', 'chariot', 'ballista']) battle[`soldier_${side}_${kind}`] = beastOfWar(color, kind);
  }
  for (const [name, img] of Object.entries(battle)) {
    img.save(path.join(bDir, `${name}.png`));
    out.battle.push(`/assets/battle/${name}.png`);
  }
  fs.writeFileSync(path.join(ASSETS, 'battle.atlas'), atlasText(out.battle));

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

  const mapsData = path.join(CLIENT, 'data', 'maps');
  fs.mkdirSync(mapsData, { recursive: true });
  const mapPreviews = [];
  for (const name of ['italy', 'italy_slice']) {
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

  // contact sheet: UI + icons on a neutral background, then the maps
  const cols = 12, cellPx = 72;
  const rows = Math.ceil(preview.length / cols);
  const sheetW = Math.max(cols * cellPx, MAP_W), sheetH = rows * cellPx + mapPreviews.length * (MAP_H + 8);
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
  mapPreviews.forEach((img, i) => blit(img, 0, rows * cellPx + i * (MAP_H + 8)));
  const prevPath = path.resolve(ROOT, PREVIEW);
  sheet.save(prevPath);
  console.log(`art: ${out.ui.length} ui images, ${out.battle.length} battle images, 2 maps; preview ${path.relative(ROOT, prevPath)}`);
}

if (isMainThread) main();
else battleField(workerData.kind, workerData.winter).save(workerData.file);
void decode;
