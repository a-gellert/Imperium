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
'use strict';

const fs = require('fs');
const path = require('path');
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

// ------------------------------------------------------------------ helpers
const clamp = (v, a, b) => (v < a ? a : v > b ? b : v);
const smooth = (e0, e1, x) => {
  const t = clamp((x - e0) / (e1 - e0), 0, 1);
  return t * t * (3 - 2 * t);
};
const hex = (h) => [parseInt(h.slice(1, 3), 16), parseInt(h.slice(3, 5), 16), parseInt(h.slice(5, 7), 16)];
const mix = (a, b, t) => [a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t];

function rng(seed) {
  let a = seed >>> 0;
  return () => {
    a = (a + 0x6d2b79f5) >>> 0;
    let t = a;
    t = Math.imul(t ^ (t >>> 15), t | 1);
    t ^= t + Math.imul(t ^ (t >>> 7), t | 61);
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
  };
}

function hash2(x, y, seed) {
  let h = (Math.imul(x, 374761393) + Math.imul(y, 668265263) + Math.imul(seed, 2147483647)) | 0;
  h = Math.imul(h ^ (h >>> 13), 1274126177);
  return ((h ^ (h >>> 16)) >>> 0) / 4294967296;
}
function vnoise(x, y, seed) {
  const xi = Math.floor(x), yi = Math.floor(y);
  const xf = x - xi, yf = y - yi;
  const u = xf * xf * (3 - 2 * xf), v = yf * yf * (3 - 2 * yf);
  const a = hash2(xi, yi, seed), b = hash2(xi + 1, yi, seed);
  const c = hash2(xi, yi + 1, seed), d = hash2(xi + 1, yi + 1, seed);
  return a + (b - a) * u + (c - a) * v + (a - b - c + d) * u * v;
}
function fbm(x, y, seed, oct = 4) {
  let s = 0, amp = 0.5, f = 1;
  for (let i = 0; i < oct; i++) {
    s += amp * vnoise(x * f, y * f, seed + i * 17);
    f *= 2;
    amp *= 0.5;
  }
  return s / (1 - Math.pow(0.5, oct));
}

// RGBA float image with straight alpha.
class Img {
  constructor(w, h) {
    this.w = w;
    this.h = h;
    this.d = new Float32Array(w * h * 4);
  }
  fill(fn) {
    for (let y = 0; y < this.h; y++) {
      for (let x = 0; x < this.w; x++) {
        const c = fn(x + 0.5, y + 0.5);
        const i = (y * this.w + x) * 4;
        this.d[i] = c[0];
        this.d[i + 1] = c[1];
        this.d[i + 2] = c[2];
        this.d[i + 3] = c.length > 3 ? c[3] : 1;
      }
    }
    return this;
  }
  // Composites colour `col` with coverage cov(x, y) in 0..1 (over operator).
  paint(cov, col, alpha = 1, x0 = 0, y0 = 0, x1 = this.w, y1 = this.h) {
    x0 = Math.max(0, Math.floor(x0));
    y0 = Math.max(0, Math.floor(y0));
    x1 = Math.min(this.w, Math.ceil(x1));
    y1 = Math.min(this.h, Math.ceil(y1));
    for (let y = y0; y < y1; y++) {
      for (let x = x0; x < x1; x++) {
        const a = cov(x + 0.5, y + 0.5) * alpha;
        if (a <= 0) continue;
        const i = (y * this.w + x) * 4;
        const da = this.d[i + 3];
        const oa = a + da * (1 - a);
        const c = typeof col === 'function' ? col(x + 0.5, y + 0.5) : col;
        for (let k = 0; k < 3; k++) this.d[i + k] = (c[k] * a + this.d[i + k] * da * (1 - a)) / oa;
        this.d[i + 3] = oa;
      }
    }
    return this;
  }
  save(file) {
    const buf = Buffer.alloc(this.w * this.h * 4);
    for (let i = 0; i < this.w * this.h * 4; i++) {
      buf[i] = Math.round(clamp((i & 3) === 3 ? this.d[i] * 255 : this.d[i], 0, 255));
    }
    write(file, this.w, this.h, buf);
  }
}

// Signed distance helpers (pixel space, negative inside).
const S = {
  circle: (cx, cy, r) => (x, y) => Math.hypot(x - cx, y - cy) - r,
  ellipse: (cx, cy, rx, ry) => (x, y) => (Math.hypot((x - cx) / rx, (y - cy) / ry) - 1) * Math.min(rx, ry),
  rect: (cx, cy, hw, hh, r = 0) => (x, y) => {
    const qx = Math.abs(x - cx) - hw + r, qy = Math.abs(y - cy) - hh + r;
    return Math.hypot(Math.max(qx, 0), Math.max(qy, 0)) + Math.min(Math.max(qx, qy), 0) - r;
  },
  line: (ax, ay, bx, by, t) => (x, y) => {
    const px = x - ax, py = y - ay, ex = bx - ax, ey = by - ay;
    const h = clamp((px * ex + py * ey) / (ex * ex + ey * ey), 0, 1);
    return Math.hypot(px - ex * h, py - ey * h) - t / 2;
  },
  poly: (pts) => (x, y) => {
    let d = Infinity, inside = false;
    for (let i = 0, j = pts.length - 1; i < pts.length; j = i++) {
      const [ax, ay] = pts[j], [bx, by] = pts[i];
      const ex = bx - ax, ey = by - ay, px = x - ax, py = y - ay;
      const h = clamp((px * ex + py * ey) / (ex * ex + ey * ey), 0, 1);
      d = Math.min(d, Math.hypot(px - ex * h, py - ey * h));
      if ((ay > y) !== (by > y) && x < ((bx - ax) * (y - ay)) / (by - ay) + ax) inside = !inside;
    }
    return inside ? -d : d;
  },
  ring: (cx, cy, r, t) => (x, y) => Math.abs(Math.hypot(x - cx, y - cy) - r) - t / 2,
  arc: (cx, cy, r, t, a0, a1) => (x, y) => {
    let a = Math.atan2(y - cy, x - cx);
    if (a < a0) a += Math.PI * 2;
    if (a >= a0 && a <= a1) return Math.abs(Math.hypot(x - cx, y - cy) - r) - t / 2;
    const e0 = [cx + Math.cos(a0) * r, cy + Math.sin(a0) * r];
    const e1 = [cx + Math.cos(a1) * r, cy + Math.sin(a1) * r];
    return Math.min(Math.hypot(x - e0[0], y - e0[1]), Math.hypot(x - e1[0], y - e1[1])) - t / 2;
  },
  union: (...fs) => (x, y) => {
    let m = Infinity;
    for (const f of fs) m = Math.min(m, f(x, y));
    return m;
  },
  sub: (a, b) => (x, y) => Math.max(a(x, y), -b(x, y)),
  inter: (a, b) => (x, y) => Math.max(a(x, y), b(x, y)),
};
const cov1 = (sd) => (x, y) => clamp(0.5 - sd(x, y), 0, 1);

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

const ICONS = {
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
UI.panel = () => {
  const img = new Img(64, 64);
  const outer = S.rect(32, 32, 31, 31, 9);
  img.paint(cov1(outer), (x, y) => mix(hex('#6b4a2a'), hex('#4a321c'), y / 64));
  const inner = S.rect(32, 32, 28, 28, 7);
  img.paint(cov1(inner), (x, y) => {
    const n = fbm(x * 0.21, y * 0.21, 5, 3);
    return mix(hex('#f0e4c6'), hex('#e2d0a6'), 0.35 + n * 0.5);
  });
  // fine inner gold line
  img.paint(cov1((x, y) => Math.abs(S.rect(32, 32, 24.5, 24.5, 5)(x, y)) - 0.6), hex('#b08a4a'), 0.75);
  return img;
};
UI.panel_dark = () => {
  const img = new Img(64, 64);
  img.paint(cov1(S.rect(32, 32, 31, 31, 9)), hex('#2a1d12'), 0.94);
  img.paint(cov1((x, y) => Math.abs(S.rect(32, 32, 29, 29, 8)(x, y)) - 0.7), hex('#c49a52'), 0.9);
  return img;
};
UI.button = () => {
  const img = new Img(64, 64);
  img.paint(cov1(S.rect(32, 33.5, 30, 29, 9)), [40, 26, 14], 0.55); // drop
  img.paint(cov1(S.rect(32, 32, 30, 29, 9)), [70, 52, 34]); // rim
  img.paint(cov1(S.rect(32, 32, 28, 27, 8)), (x, y) => mix([255, 255, 255], [214, 214, 214], y / 64));
  img.paint(cov1(S.rect(32, 20, 25, 8, 6)), [255, 255, 255], 0.35); // gloss
  return img;
};
UI.tab = () => {
  const img = new Img(64, 64);
  img.paint(cov1(S.rect(32, 32, 30, 29, 6)), (x, y) => mix([255, 255, 255], [225, 225, 225], y / 64));
  return img;
};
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
const MAP_W = 880, MAP_H = 648;
// Hand layouts for scenarios whose graph is not a grid (fractions of the map size).
const LAYOUTS = {
  italy: {
    roma: [0.34, 0.47],
    ostia: [0.16, 0.6],
    tibur: [0.44, 0.27],
    capua: [0.55, 0.52],
    beneventum: [0.7, 0.45],
    bovianum: [0.72, 0.2],
    luceria: [0.84, 0.66],
    aesernia: [0.88, 0.3],
  },
};

const TERRAIN_INK = hex('#5e4a32');

function buildMap(name, scenario) {
  const provs = scenario.provinces;
  const n = provs.length;
  const R = rng(1000 + n);
  let sites;
  let cell;
  let grid = null; // inner box of a grid layout
  if (LAYOUTS[name]) {
    sites = provs.map((p) => {
      const f = LAYOUTS[name][p.key] || [0.5, 0.5];
      return [f[0] * MAP_W, f[1] * MAP_H];
    });
    cell = 150;
  } else {
    const cols = n <= 8 ? 4 : 6;
    const rows = Math.ceil(n / cols);
    const mx = 96, my = 84;
    const cw = (MAP_W - 2 * mx) / (cols - 1), ch = (MAP_H - 2 * my) / (rows - 1);
    cell = Math.min(cw, ch);
    grid = [mx, my, MAP_W - mx, MAP_H - my];
    sites = provs.map((_, i) => {
      const c = i % cols, r = Math.floor(i / cols);
      return [mx + c * cw + (R() - 0.5) * cw * 0.34, my + r * ch + (R() - 0.5) * ch * 0.34];
    });
  }
  const key2id = new Map(provs.map((p, i) => [p.key, i]));
  const W = MAP_W, H = MAP_H;
  // Land follows the road graph: discs at the sites plus capsules along every neighbour link,
  // so connected provinces never get a lake between them.
  const links = [];
  for (let i = 0; i < n; i++) {
    for (const nb of provs[i].neighbors || []) {
      const j = key2id.get(nb);
      if (j !== undefined && j > i) links.push([sites[i], sites[j]]);
    }
  }
  const graphDist = (px, py) => {
    let m = Infinity;
    for (const [a, b] of links) {
      const ex = b[0] - a[0], ey = b[1] - a[1];
      const h = clamp(((px - a[0]) * ex + (py - a[1]) * ey) / (ex * ex + ey * ey), 0, 1);
      const d = Math.hypot(px - a[0] - ex * h, py - a[1] - ey * h);
      if (d < m) m = d;
    }
    return m;
  };
  const owner = new Int16Array(W * H);
  const bis = new Float32Array(W * H);
  const land = new Float32Array(W * H);
  const reach = cell * (LAYOUTS[name] ? 0.62 : 0.6);
  for (let y = 0; y < H; y++) {
    for (let x = 0; x < W; x++) {
      const px = x + 0.5, py = y + 0.5;
      let a = -1, b = -1, da = Infinity, db = Infinity;
      for (let i = 0; i < n; i++) {
        const d = (px - sites[i][0]) ** 2 + (py - sites[i][1]) ** 2;
        if (d < da) {
          db = da; b = a; da = d; a = i;
        } else if (d < db) {
          db = d; b = i;
        }
      }
      const k = y * W + x;
      owner[k] = a;
      if (b >= 0) {
        const sx = sites[b][0] - sites[a][0], sy = sites[b][1] - sites[a][1];
        bis[k] = (db - da) / (2 * Math.hypot(sx, sy));
      } else bis[k] = 1e9;
      // coastline: distance field to the site cloud plus noise; positive = land
      const edge = Math.min(px, py, W - px, H - py);
      land[k] = reach - Math.min(Math.sqrt(da), graphDist(px, py)) + (fbm(px * 0.018, py * 0.018, 77, 5) - 0.5) * 70 + Math.min(0, edge - 26) * 2.2;
      // grid maps: everything inside the outer ring of sites is land (no inland lakes)
      if (grid && px > grid[0] && px < grid[2] && py > grid[1] && py < grid[3]) land[k] = Math.max(land[k], 30);
    }
  }
  const isLand = (k) => land[k] > 0;
  const img = new Img(W, H);
  const sea0 = hex('#3f6f8c'), sea1 = hex('#7fb0bf');
  const paper0 = hex('#efe3c0'), paper1 = hex('#d9c89c');
  const TERRAIN_TINT = { plains: hex('#e9e0b4'), hills: hex('#dccb98'), mountains: hex('#cdbb94'), forest: hex('#c9cf98') };
  for (let y = 0; y < H; y++) {
    for (let x = 0; x < W; x++) {
      const k = y * W + x, i = k * 4;
      const n1 = fbm(x * 0.012, y * 0.012, 3, 5);
      let c;
      if (isLand(k)) {
        const ter = TERRAIN_TINT[provs[owner[k]].terrain] || paper0;
        c = mix(mix(paper0, paper1, n1), ter, 0.55);
        c = mix(c, hex('#f7efd6'), smooth(0, 18, land[k]) * 0 + (1 - smooth(0, 10, land[k])) * 0.35);
      } else {
        const depth = smooth(0, 60, -land[k]);
        c = mix(sea1, sea0, depth * 0.85 + n1 * 0.15);
        // wave strokes
        const w = Math.sin((x * 0.09 + y * 0.35 + fbm(x * 0.03, y * 0.03, 8, 3) * 9) * 1.0);
        if (w > 0.93 && depth > 0.25) c = mix(c, [230, 240, 240], 0.25);
      }
      img.d[i] = c[0]; img.d[i + 1] = c[1]; img.d[i + 2] = c[2]; img.d[i + 3] = 1;
    }
  }
  // shallow-water halo and dark coastline
  img.paint((x, y) => {
    const k = Math.floor(y) * W + Math.floor(x);
    return land[k] <= 0 ? (1 - smooth(0, 14, -land[k])) * 0.55 : 0;
  }, [214, 232, 226]);
  img.paint((x, y) => {
    const k = Math.floor(y) * W + Math.floor(x);
    return clamp(1.3 - Math.abs(land[k]) / 1.1, 0, 1);
  }, hex('#3b3226'));

  // relief decorations (seeded, kept away from province centres and borders)
  const dec = rng(4242 + n);
  const centroids = [];
  for (let i = 0; i < n; i++) centroids.push([0, 0, 0]);
  for (let k = 0; k < W * H; k++) {
    if (!isLand(k)) continue;
    const c = centroids[owner[k]];
    c[0] += k % W; c[1] += Math.floor(k / W); c[2] += 1;
  }
  const centers = centroids.map((c, i) => (c[2] ? [c[0] / c[2] + 0.5, c[1] / c[2] + 0.5] : sites[i]));
  for (let i = 0; i < n; i++) {
    const t = provs[i].terrain;
    const count = t === 'plains' ? 10 : t === 'forest' ? 16 : 9;
    let placed = 0;
    for (let tries = 0; tries < 400 && placed < count; tries++) {
      const x = sites[i][0] + (dec() - 0.5) * cell * 1.3;
      const y = sites[i][1] + (dec() - 0.5) * cell * 1.3;
      if (x < 4 || y < 4 || x >= W - 4 || y >= H - 4) continue;
      const k = Math.floor(y) * W + Math.floor(x);
      if (owner[k] !== i || !isLand(k) || land[k] < 14 || bis[k] < 14) continue;
      if (Math.hypot(x - centers[i][0], y - centers[i][1]) < 40) continue;
      placed++;
      if (t === 'mountains') {
        const s = 9 + dec() * 5;
        const tri = S.poly([[x - s, y + s * 0.7], [x, y - s], [x + s, y + s * 0.7]]);
        img.paint(cov1(tri), hex('#a89474'), 1, x - s - 2, y - s - 2, x + s + 2, y + s + 2);
        img.paint(cov1(S.poly([[x, y - s], [x + s, y + s * 0.7], [x + s * 0.15, y + s * 0.7]])), hex('#7d6a50'), 1, x - s - 2, y - s - 2, x + s + 2, y + s + 2);
        img.paint(cov1(S.poly([[x - s * 0.33, y - s * 0.33], [x, y - s], [x + s * 0.3, y - s * 0.4]])), [246, 244, 236], 0.9, x - s, y - s - 2, x + s, y);
        img.paint(cov1((px, py) => Math.abs(tri(px, py)) - 0.6), TERRAIN_INK, 0.8, x - s - 2, y - s - 2, x + s + 2, y + s + 2);
      } else if (t === 'hills') {
        const s = 8 + dec() * 4;
        img.paint(cov1(S.arc(x, y + s * 0.6, s, 2, Math.PI * 1.1, Math.PI * 1.9)), TERRAIN_INK, 0.55, x - s - 3, y - s, x + s + 3, y + s);
      } else if (t === 'forest') {
        const s = 5 + dec() * 2.5;
        img.paint(cov1(S.rect(x, y + s * 0.9, 1, s * 0.6)), hex('#5a4630'), 0.8, x - 3, y, x + 3, y + s * 2);
        img.paint(cov1(S.circle(x, y, s)), hex('#6d8a4a'), 0.95, x - s - 2, y - s - 2, x + s + 2, y + s + 2);
        img.paint(cov1((px, py) => Math.abs(Math.hypot(px - x, py - y) - s) - 0.5), hex('#3f5230'), 0.8, x - s - 2, y - s - 2, x + s + 2, y + s + 2);
      } else {
        const s = 4 + dec() * 2;
        img.paint(cov1(S.union(S.line(x - s, y, x - s * 0.4, y - s, 1.2), S.line(x, y, x, y - s * 1.2, 1.2), S.line(x + s, y, x + s * 0.4, y - s, 1.2))), hex('#8a8a52'), 0.55, x - s - 2, y - s * 1.5, x + s + 2, y + 2);
      }
    }
  }

  // roads between neighbours (dashed), drawn before borders
  const edges = [];
  for (let i = 0; i < n; i++) {
    for (const nb of provs[i].neighbors || []) {
      const j = key2id.get(nb);
      if (j === undefined || j < i) continue;
      edges.push([i, j]);
    }
  }
  for (const [i, j] of edges) {
    const [ax, ay] = centers[i], [bx, by] = centers[j];
    const len = Math.hypot(bx - ax, by - ay);
    const ux = (bx - ax) / len, uy = (by - ay) / len;
    const start = 20, end = len - 20;
    for (let s = start; s < end; s += 11) {
      const s1 = Math.min(end, s + 6);
      const x0 = ax + ux * s, y0 = ay + uy * s, x1 = ax + ux * s1, y1 = ay + uy * s1;
      img.paint(cov1(S.line(x0, y0, x1, y1, 2.6)), hex('#7a5a36'), 0.85, Math.min(x0, x1) - 3, Math.min(y0, y1) - 3, Math.max(x0, x1) + 3, Math.max(y0, y1) + 3);
    }
  }

  // province borders (dark) and rivers along shared borders
  const riverPairs = new Set();
  for (const e of scenario.river_edges || []) {
    const a = key2id.get(e[0]), b = key2id.get(e[1]);
    if (a !== undefined && b !== undefined) riverPairs.add(Math.min(a, b) + ':' + Math.max(a, b));
  }
  // second-nearest owner for river tests
  const second = (x, y, a) => {
    let b = -1, db = Infinity;
    for (let i = 0; i < n; i++) {
      if (i === a) continue;
      const d = (x - sites[i][0]) ** 2 + (y - sites[i][1]) ** 2;
      if (d < db) { db = d; b = i; }
    }
    return b;
  };
  img.paint((x, y) => {
    const k = Math.floor(y) * W + Math.floor(x);
    if (!isLand(k)) return 0;
    return clamp(1.25 - bis[k] / 1.0, 0, 1) * smooth(0, 3, land[k]);
  }, hex('#4a3826'), 0.9);
  if (riverPairs.size) {
    img.paint((x, y) => {
      const k = Math.floor(y) * W + Math.floor(x);
      if (!isLand(k) || bis[k] > 4) return 0;
      const a = owner[k], b = second(x, y, a);
      if (!riverPairs.has(Math.min(a, b) + ':' + Math.max(a, b))) return 0;
      return clamp(3.2 - bis[k], 0, 1);
    }, hex('#3f7fb0'), 1);
  }
  // compass rose, bottom-left
  {
    const cx = 52, cy = H - 52;
    img.paint(cov1(S.circle(cx, cy, 22)), [240, 230, 205], 0.7, cx - 30, cy - 30, cx + 30, cy + 30);
    img.paint(cov1(S.ring(cx, cy, 22, 1.6)), TERRAIN_INK, 0.9, cx - 30, cy - 30, cx + 30, cy + 30);
    img.paint(cov1(S.poly([[cx, cy - 30], [cx + 6, cy], [cx, cy + 30], [cx - 6, cy]])), hex('#7a2c1e'), 0.95, cx - 34, cy - 34, cx + 34, cy + 34);
    img.paint(cov1(S.poly([[cx - 30, cy], [cx, cy - 6], [cx + 30, cy], [cx, cy + 6]])), TERRAIN_INK, 0.9, cx - 34, cy - 34, cx + 34, cy + 34);
  }
  // vignette
  img.paint((x, y) => {
    const dx = Math.abs(x - W / 2) / (W / 2), dy = Math.abs(y - H / 2) / (H / 2);
    return smooth(0.7, 1.08, Math.pow(dx ** 4 + dy ** 4, 0.25)) * 0.45;
  }, [40, 26, 14]);

  // province masks: white, inset from the borders, half resolution (stretched ×2 at runtime)
  const masks = [];
  for (let i = 0; i < n; i++) {
    let x0 = W, y0 = H, x1 = 0, y1 = 0;
    for (let k = 0; k < W * H; k++) {
      if (owner[k] !== i || !isLand(k)) continue;
      const x = k % W, y = Math.floor(k / W);
      if (x < x0) x0 = x; if (y < y0) y0 = y; if (x > x1) x1 = x; if (y > y1) y1 = y;
    }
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
            if (owner[k] !== i || !isLand(k)) continue;
            a += smooth(1.5, 5, bis[k]) * smooth(0, 4, land[k]);
          }
        }
        const j = (my * mw + mx) * 4;
        m.d[j] = 255; m.d[j + 1] = 255; m.d[j + 2] = 255; m.d[j + 3] = a / 4;
      }
    }
    masks.push({ img: m, x: x0, y: y0, w: mw * 2, h: mh * 2 });
  }
  const layout = {
    map_version: 1,
    scenario: name,
    width: W,
    height: H,
    cell: Math.round(cell),
    provinces: provs.map((p, i) => ({
      id: i + 1,
      key: p.key,
      site: [Math.round(sites[i][0] * 10) / 10, Math.round(sites[i][1] * 10) / 10],
      center: [Math.round(centers[i][0]), Math.round(centers[i][1])],
      mask: { image: `${name}_p${i + 1}`, x: masks[i].x, y: masks[i].y, w: masks[i].w, h: masks[i].h },
    })),
    reach: Math.round(reach),
  };
  return { img, masks, layout };
}

// ------------------------------------------------------------------ battle art
const FIELD_W = 880, FIELD_H = 587;
function battleField() {
  const img = new Img(FIELD_W, FIELD_H).fill((x, y) => {
    const n = fbm(x * 0.008, y * 0.008, 11, 5);
    const m = fbm(x * 0.05, y * 0.05, 12, 3);
    let c = mix(hex('#8da35f'), hex('#6f8a49'), n);
    c = mix(c, hex('#a4ad6a'), smooth(0.62, 0.8, fbm(x * 0.004, y * 0.006, 13, 3)) * 0.6);
    return mix(c, hex('#5d7a3e'), m * 0.25);
  });
  const r = rng(99);
  for (let i = 0; i < 2200; i++) {
    const x = r() * FIELD_W, y = r() * FIELD_H, s = 2 + r() * 3;
    img.paint(cov1(S.line(x, y, x + (r() - 0.5) * 2, y - s, 1)), hex('#4f6b34'), 0.35, x - 3, y - s - 2, x + 3, y + 2);
  }
  for (let i = 0; i < 40; i++) {
    const x = r() * FIELD_W, y = r() * FIELD_H, s = 2 + r() * 2.5;
    img.paint(cov1(S.ellipse(x, y, s * 1.3, s)), hex('#9c9480'), 0.8, x - 6, y - 6, x + 6, y + 6);
  }
  img.paint((x, y) => {
    const dx = Math.abs(x - FIELD_W / 2) / (FIELD_W / 2), dy = Math.abs(y - FIELD_H / 2) / (FIELD_H / 2);
    return smooth(0.75, 1.1, Math.pow(dx ** 4 + dy ** 4, 0.25)) * 0.5;
  }, [30, 30, 12]);
  return img;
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
function unitBlock() {
  // Formation texture: ranks of shields/heads in grey (tinted by side colour at runtime).
  const img = new Img(96, 32);
  img.paint(cov1(S.rect(48, 16, 47, 15, 4)), [70, 70, 70]);
  img.paint(cov1(S.rect(48, 16, 45, 13, 3)), [205, 205, 205]);
  for (let r = 0; r < 3; r++) {
    for (let c = 0; c < 11; c++) {
      const x = 8 + c * 8 + (r % 2) * 4, y = 7 + r * 9;
      img.paint(cov1(S.circle(x, y, 3.2)), [255, 255, 255], 1, x - 5, y - 5, x + 5, y + 5);
      img.paint(cov1(S.ring(x, y, 3.2, 1)), [90, 90, 90], 1, x - 5, y - 5, x + 5, y + 5);
    }
  }
  img.paint(cov1(S.rect(48, 3, 45, 1.2)), [255, 255, 255], 0.8);
  return img;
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
  const battle = { field: battleField(), water: waterTile(), ford: fordTile(), unit: unitBlock() };
  for (const [name, img] of Object.entries(battle)) {
    img.save(path.join(bDir, `${name}.png`));
    out.battle.push(`/assets/battle/${name}.png`);
  }
  fs.writeFileSync(path.join(ASSETS, 'battle.atlas'), atlasText(out.battle));

  const mapsData = path.join(CLIENT, 'data', 'maps');
  fs.mkdirSync(mapsData, { recursive: true });
  const mapPreviews = [];
  for (const name of ['italy', 'italy_slice']) {
    const scenario = JSON.parse(fs.readFileSync(path.join(ROOT, 'content', 'scenarios', name, `${name}.json`), 'utf8'));
    const { img, masks, layout } = buildMap(name, scenario);
    const dir = path.join(ASSETS, 'maps');
    img.save(path.join(dir, `${name}_base.png`));
    const files = [`/assets/maps/${name}_base.png`];
    masks.forEach((m, i) => {
      m.img.save(path.join(dir, `${name}_p${i + 1}.png`));
      files.push(`/assets/maps/${name}_p${i + 1}.png`);
    });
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

main();
void decode;
