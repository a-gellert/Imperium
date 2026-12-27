// vases_hd.js — a copy of ../art/vases.js drawing at scale K=4 for the trailer; writes only to out/trailer/art/.
//   node tools/trailer/vases_hd.js            all pictures, one process each
'use strict';
const fs = require('fs');
const path = require('path');
const { fork } = require('child_process');
const { clamp, mix, hex, fbm, Img, S, cov1 } = require('../art/canvas.js');

const K = 4;
const OUT = path.resolve(__dirname, '..', '..', 'out', 'trailer', 'art');
const W = 612, H = 156;
const GROUND = 134;  // where the figures stand
const CLAY = hex('#c9713a'), CLAY_D = hex('#a9552a'), INK = hex('#1c120d'), LINE = hex('#d98a4e');
const WHITE = hex('#f1e3c6'), WINE = hex('#7c2018');

class Vase {
  constructor(bare) {
    this.bare = bare;
    this.img = new Img(W * K, H * K);
    if (!bare) this.img.fill((X, Y) => {
      const x = X / K, y = Y / K;
      const edge = Math.hypot((x - W / 2) / (W * 0.62), (y - H / 2) / (H * 0.95));
      const c = mix(CLAY, CLAY_D, clamp(edge * edge * 0.75 + (fbm(x * 0.018, y * 0.03, 3, 4) - 0.5) * 0.7, 0, 1));
      const grain = (fbm(x * 0.35, y * 0.35, 9, 2) - 0.5) * 16;
      return c.map((v) => clamp(v + grain, 0, 255));
    });
  }
  // a shape inside a box, painted at scale K
  put(sd, box, col = INK, alpha = 1) {
    const [x0, y0, x1, y1] = box;
    const c = cov1((x, y) => sd(x / K, y / K) * K);
    // on a transparent background the clay rims only separate figures: keep them atop what is drawn
    const img = this.img;
    const cov = this.bare && col === CLAY ? (x, y) => c(x, y) * img.d[(Math.floor(y) * img.w + Math.floor(x)) * 4 + 3] : c;
    img.paint(cov, col, alpha, (x0 - 3) * K, (y0 - 3) * K, (x1 + 3) * K, (y1 + 3) * K);
    return this;
  }
  poly(pts, col, alpha) {
    const xs = pts.map((p) => p[0]), ys = pts.map((p) => p[1]);
    return this.put(S.poly(pts), [Math.min(...xs), Math.min(...ys), Math.max(...xs), Math.max(...ys)], col, alpha);
  }
  line(pts, w, col, alpha) {
    const xs = pts.map((p) => p[0]), ys = pts.map((p) => p[1]);
    const parts = [];
    for (let i = 1; i < pts.length; i++) parts.push(S.line(pts[i - 1][0], pts[i - 1][1], pts[i][0] + 0.001, pts[i][1], w));
    return this.put(S.union(...parts), [Math.min(...xs) - w, Math.min(...ys) - w, Math.max(...xs) + w, Math.max(...ys) + w], col, alpha);
  }
  circle(x, y, r, col, alpha) { return this.put(S.circle(x, y, r), [x - r, y - r, x + r, y + r], col, alpha); }
  ellipse(x, y, rx, ry, col, alpha) { return this.put(S.ellipse(x, y, rx, ry), [x - rx, y - ry, x + rx, y + ry], col, alpha); }
  ring(x, y, r, w, col, alpha) { return this.put(S.ring(x, y, r, w), [x - r - w, y - r - w, x + r + w, y + r + w], col, alpha); }

  // bands above and below: tongues and a Greek key
  frame() {
    this.put(S.rect(W / 2, 4, W, 4.5), [0, 0, W, 9]);
    for (let x = 6; x < W; x += 12) this.put(S.union(S.rect(x, 12.5, 3.6, 4), S.circle(x, 16, 3.6)), [x - 5, 8, x + 5, 20], (x / 12) % 2 < 1 ? INK : WINE);
    this.put(S.rect(W / 2, GROUND + 1.4, W, 1.2), [0, GROUND, W, GROUND + 3]);
    this.put(S.rect(W / 2, H - 1, W, 1.4), [0, H - 3, W, H]);
    for (let x = 4; x < W; x += 20) {
      const y0 = GROUND + 6, y1 = H - 5;
      this.line([[x, y1], [x, y0], [x + 14, y0], [x + 14, y1 - 4], [x + 6, y1 - 4], [x + 6, y0 + 4.5]], 1.9);
      this.line([[x, y1], [x + 20, y1]], 1.9);
    }
    return this;
  }
}

// ---------------------------------------------------------------- figures
// A figure is authored 100 units tall, facing right, feet at (0, 0), y up. `f` mirrors it.
function local(x, y, s, f) {
  const at = (p) => [x + f * s * p[0], y - s * p[1]];
  return { at, all: (pts) => pts.map(at) };
}

function head(v, L, s, o = {}) {
  const [hx, hy] = o.head || [2, 91];
  const p = (pts) => L.all(pts.map(([a, b]) => [a + hx - 2, b + hy - 91]));
  const c = (a, b) => L.at([a + hx - 2, b + hy - 91]);
  v.line([L.at([hx - 3, hy - 14]), L.at([hx - 1, hy - 5])], 7 * s);
  v.ellipse(...c(1, 92), 6.6 * s, 7.6 * s);
  v.poly(p([[5, 97], [8.2, 93], [11, 89.4], [8, 87], [7.4, 84], [2, 84]]));
  if (o.helmet) {
    v.poly(p([[-6, 84], [-6.5, 95], [-2, 101], [4, 101], [8.6, 96], [9, 90], [5, 90.5], [6, 82], [2, 81]]));
    v.put(S.arc(...c(0, 92), 13 * s, 5 * s, -Math.PI * 0.98, -Math.PI * 0.18), [c(-18, 0)[0] - 40 * s, c(0, 112)[1], c(18, 0)[0] + 40 * s, c(0, 80)[1]], o.crest || WINE);
    v.line(p([[3.4, 91], [7.4, 91]]), 1.5 * s, LINE);
    v.line(p([[-6, 96], [-1, 98], [5, 97.5]]), 0.9 * s, LINE);
    return;
  }
  if (o.beard !== false && !o.woman) v.poly(p([[1, 87], [8, 86.4], [8.6, 80], [5, 76.5], [1.4, 81]]));
  if (o.woman) { v.circle(...c(-6, 92), 4 * s); v.ellipse(...c(5.6, 90), 3.4 * s, 4.6 * s, WHITE); }
  v.line(p([[4.2, 92.6], [6.8, 92.6]]), 1.3 * s, o.woman ? INK : LINE);
  if (o.wreath) v.line(p([[-5.6, 93], [-1, 96.4], [6, 96.6]]), 2 * s, o.wreath === true ? WHITE : o.wreath);
  else v.line(p([[-4.6, 90], [0, 94.6], [5.6, 95.4]]), 0.9 * s, LINE);
}

const limb = (v, L, s, pts, w, col) => v.line(L.all(pts), w * s, col);
const hand = (v, L, s, p) => v.circle(...L.at(p), 2.9 * s);

// o: { arm: [elbow, hand], arm2, staff, spear, robe colour band, woman, wreath, scale, face, cup, scroll, torch }
function citizen(v, x, o = {}) {
  const s = (o.scale || 1) * 1.02, f = o.face || 1, L = local(x, o.y || GROUND, s, f);
  const P = (pts) => L.all(pts);
  if (o.staff) v.line(P([[o.staff, 0], [o.staff + 1, 84]]), 2.2 * s);
  v.ellipse(...L.at([5, 2.4]), 6.4 * s, 2.5 * s);
  v.ellipse(...L.at([-4, 2.4]), 6.4 * s, 2.5 * s);
  v.poly(P([[-8, 79], [5, 80.5], [10, 74], [9.4, 58], [10, 40], [13, 20], [12, 5], [-11, 5], [-12.4, 26], [-10.6, 48], [-12, 66]]));
  if (o.arm2) { limb(v, L, s, [[-4, 74], ...o.arm2], 5.4); hand(v, L, s, o.arm2[1]); }
  // folds of the cloak
  const band = o.robe || WINE;
  v.poly(P([[-8, 78], [-3, 79], [9.6, 52], [10, 44]]), band);
  v.poly(P([[10, 24], [13, 20], [12, 6], [7, 6]]), band);
  for (const [a, b] of [[[-9, 66], [6, 36]], [[-10, 54], [5, 22]], [[-10, 40], [0, 8]], [[-11, 26], [-6, 7]], [[7, 38], [6, 8]]]) v.line(P([a, b]), 0.95 * s, LINE);
  if (o.arm) {
    v.line(P([[4, 75], ...o.arm]), 7.2 * s, CLAY, 0.9);
    limb(v, L, s, [[4, 75], ...o.arm], 5.6, o.woman ? WHITE : INK);
    if (!o.woman) hand(v, L, s, o.arm[1]);
  }
  head(v, L, s, o);
  const h = o.arm && o.arm[1];
  if (o.scroll) { v.line(P([[h[0] - 1, h[1] - 8], [h[0] + 2, h[1] + 9]]), 5 * s, WHITE); v.line(P([[h[0] - 1, h[1] - 4], [h[0] + 1, h[1] + 5]]), 0.8 * s); }
  if (o.cup) { v.put(S.inter(S.circle(...L.at([h[0] + 3, h[1] + 6]), 6 * s), (px, py) => L.at([0, h[1] + 6])[1] - py), [x - 90 * s, 0, x + 90 * s, H]); }
  if (o.torch) torch(v, ...L.at(h), s);
  if (o.dagger) v.poly(P([[h[0], h[1] + 2], [h[0] + 15, h[1] - 1], [h[0], h[1] - 2.4]]), WHITE);
  if (o.sack) { const [cx, cy] = L.at([-13, 70]); v.ellipse(cx, cy, 11 * s, 14 * s); v.line([[cx - 6 * s, cy - 6 * s], [cx + 5 * s, cy + 6 * s]], 0.9, LINE); }
  return L;
}

function seated(v, x, o = {}) {
  const s = (o.scale || 1) * 1.02, f = o.face || 1, L = local(x, o.y || GROUND, s, f);
  const P = (pts) => L.all(pts);
  // chair with curved legs
  if (o.throne) {
    v.poly(P([[-19, 0], [-15, 0], [-13, 60], [-18, 74], [-20, 60]]));
    v.poly(P([[-18, 34], [14, 34], [14, 39], [-18, 39]]));
    v.poly(P([[9, 0], [13, 0], [13, 36], [9, 36]]));
    v.circle(...L.at([-18.5, 75]), 3 * s, WHITE);
  } else if (o.ground !== true) {
    v.poly(P([[-14, 33], [12, 33], [12, 37], [-14, 37]]));
    v.line(P([[-11, 34], [6, 0]]), 2.4 * s);
    v.line(P([[9, 34], [-8, 0]]), 2.4 * s);
  }
  const dy = o.ground === true ? -30 : 0;
  const Q = (pts) => L.all(pts.map(([a, b]) => [a, b + dy]));
  if (o.ground === true) v.poly(Q([[-13, 32], [2, 31], [20, 32], [24, 36], [14, 56], [2, 50], [-10, 44]]));
  else {
    v.poly(Q([[-12, 38], [16, 38], [21, 44], [19, 50], [-8, 52]]));
    v.poly(Q([[12, 48], [21, 47], [20, 24], [22, 5], [9, 5], [12, 26]]));
    v.ellipse(...L.at([19, 2.4]), 6.4 * s, 2.4 * s);
    v.line(Q([[14, 44], [15, 8]]), 0.9 * s, LINE);
  }
  v.poly(Q([[-9, 82], [3, 83], [8, 74], [6, 50], [-11, 40], [-12, 66]]));
  v.poly(Q([[-9, 81], [-4, 82], [7, 56], [6, 48]]), o.robe || WINE);
  for (const [a, b] of [[[-10, 68], [2, 46]], [[-10, 56], [-2, 42]]]) v.line(Q([a, b]), 0.95 * s, LINE);
  if (o.arm) { const A = o.arm.map(([a, b]) => [a, b + dy]); v.line(P([[3, 77 + dy], ...A]), 7 * s, CLAY, 0.9); limb(v, L, s, [[3, 77 + dy], ...A], 5.4); hand(v, L, s, A[1]); }
  if (o.staff) v.line(P([[o.staff, 0], [o.staff, 92]]), 2.2 * s);
  head(v, L, s, { ...o, head: [o.bow ? 5 : 1, 94 + dy - (o.bow ? 5 : 0)] });
  return L;
}

const EMBLEMS = {
  dot: (v, x, y, r) => v.circle(x, y, r * 0.3, WHITE),
  rays: (v, x, y, r) => { for (let i = 0; i < 8; i++) { const a = (i * Math.PI) / 4; v.line([[x, y], [x + Math.cos(a) * r * 0.66, y + Math.sin(a) * r * 0.66]], 1.6, WHITE); } },
  bars: (v, x, y, r) => { for (const d of [-0.36, 0, 0.36]) v.line([[x + d * r, y - r * 0.6], [x + d * r, y + r * 0.6]], 1.8, WHITE); },
  bull: (v, x, y, r) => { v.ellipse(x, y + r * 0.1, r * 0.42, r * 0.3, WHITE); v.put(S.arc(x, y - r * 0.32, r * 0.36, 2, 0, Math.PI), [x - r, y - r, x + r, y + r], WHITE); },
  moon: (v, x, y, r) => v.put(S.sub(S.circle(x, y, r * 0.55), S.circle(x + r * 0.28, y - r * 0.1, r * 0.48)), [x - r, y - r, x + r, y + r], WHITE),
};

// o: { spear: [from, to], shield: [x, y], emblem, stride, sword, fallen }
function warrior(v, x, o = {}) {
  const s = (o.scale || 1) * 1.0, f = o.face || 1, L = local(x, o.y || GROUND, s, f);
  const P = (pts) => L.all(pts);
  const st = o.stride === undefined ? 1 : o.stride;
  limb(v, L, s, [[-3, 44], [-6 - 5 * st, 24], [-9 - 12 * st, 4]], 6.6);
  v.ellipse(...L.at([-6 - 12 * st, 2.4]), 6.2 * s, 2.5 * s);
  limb(v, L, s, [[4, 44], [6 + 9 * st, 25], [5 + 8 * st, 4]], 7);
  v.ellipse(...L.at([9 + 8 * st, 2.4]), 6.2 * s, 2.5 * s);
  for (const k of [[6 + 9 * st, 22, 5.4 + 8 * st, 8], [-6 - 5.4 * st, 21, -8.4 - 10.6 * st, 8]]) v.line(P([[k[0], k[1]], [k[2], k[3]]]), 1.1 * s, LINE);  // greaves
  v.poly(P([[-9, 79], [7, 80], [10, 70], [7, 54], [12 + 3 * st, 38], [-11 - 3 * st, 38], [-8, 54], [-11, 68]]));
  v.poly(P([[-8, 55], [7, 55], [8, 51], [-8.6, 51]]), WINE);
  for (const a of [-7, -2, 3, 8]) v.line(P([[a * 0.8, 50], [a * (1.1 + 0.2 * st), 40]]), 0.95 * s, LINE);
  v.line(P([[-7, 74], [0, 66], [6, 74]]), 0.95 * s, LINE);
  if (o.cloak) v.poly(P([[-8, 79], [-3, 80], [-16, 40], [-26, 26], [-22, 48]]), WINE);
  const spear = o.spear;
  if (spear) {
    const [a, b] = spear, d = Math.hypot(b[0] - a[0], b[1] - a[1]), ux = (b[0] - a[0]) / d, uy = (b[1] - a[1]) / d;
    v.line(P([a, b]), 2 * s);
    v.poly(P([[b[0] + ux * 11, b[1] + uy * 11], [b[0] - uy * 2.8, b[1] + ux * 2.8], [b[0] + uy * 2.8, b[1] - ux * 2.8]]), WHITE);
  }
  if (o.arm) { v.line(P([[0, 75], ...o.arm]), 7.4 * s, CLAY, 0.8); limb(v, L, s, [[0, 75], ...o.arm], 5.8); hand(v, L, s, o.arm[1]); }
  if (o.sword) { const h = o.arm[1]; v.poly(P([[h[0] - 2, h[1] + 2], [h[0] + o.sword[0], h[1] + o.sword[1]], [h[0] + 2, h[1] - 1]]), WHITE); }
  if (o.shield) {
    const [cx, cy] = L.at(o.shield), r = (o.r || 17) * s;
    v.circle(cx, cy, r + 1.3, CLAY, 0.9);
    v.circle(cx, cy, r);
    v.ring(cx, cy, r - 2.4 * s, 1.1, LINE);
    EMBLEMS[o.emblem || 'dot'](v, cx, cy, r);
  }
  head(v, L, s, { helmet: true, crest: o.crest });
  return L;
}

function horse(v, x, o = {}) {
  const s = o.scale || 1, f = o.face || 1, L = local(x, o.y || GROUND, s, f), col = o.white ? WHITE : INK, ink = o.white ? INK : LINE;
  const P = (pts) => L.all(pts), run = o.run ? 1 : 0;
  const leg = (pts, w = 5) => { v.line(P(pts), w * s, col); v.line(P([pts[pts.length - 1], [pts[pts.length - 1][0] + 3, pts[pts.length - 1][1] - 1]]), (w + 0.6) * s, col); };
  leg([[-22, 42], [-30 - 5 * run, 24], [-26 - 16 * run, 3 + 6 * run]]);
  leg([[-16, 40], [-16 - 8 * run, 24], [-20 - 14 * run, 3]]);
  leg([[18, 40], [22 + 12 * run, 24 + 8 * run], [20 + 20 * run, 3 + 16 * run]]);
  leg([[23, 42], [30 + 12 * run, 30 + 10 * run], [26 + 28 * run, 3 + 28 * run]]);
  v.line(P([[-27, 56], [-40, 48], [-42 - 6 * run, 24 + 14 * run]]), 5.4 * s, col);
  v.ellipse(...L.at([-1, 50]), 28 * s, 13.4 * s, col);
  v.poly(P([[14, 44], [30, 52], [36, 72], [41, 86], [30, 92], [18, 78], [6, 60]]), col);
  v.poly(P([[29, 90], [36, 92], [50, 78], [53, 72], [48, 69], [38, 76], [32, 78]]), col);
  v.poly(P([[31, 91], [33, 99], [37, 91]]), col);
  v.line(P([[29, 93], [18, 80], [10, 64]]), 3.4 * s, WINE);
  v.line(P([[38, 85], [41, 83.6]]), 1.6 * s, ink);
  v.line(P([[46, 72], [40, 79], [33, 82]]), 1 * s, ink);
  v.line(P([[16, 46], [24, 58]]), 1 * s, ink);
  v.line(P([[-18, 42], [-12, 52], [-18, 60]]), 1 * s, ink);
  return L;
}

function rider(v, x, o = {}) {
  const s = o.scale || 1, f = o.face || 1;
  horse(v, x, o);
  const L = local(x - f * 2 * s, (o.y || GROUND) - 24 * s, s * 0.86, f), P = (pts) => L.all(pts);
  v.line(P([[0, 44], [11, 28], [7, 8]]), 7 * s, CLAY, 0.8);
  v.line(P([[0, 44], [11, 28], [7, 8]]), 5.6 * s);
  v.poly(P([[-9, 79], [6, 80], [9, 68], [7, 40], [-9, 40], [-10, 66]]));
  v.poly(P([[-8, 79], [-2, 80], [-22, 44], [-30, 40], [-24, 56]]), WINE);
  if (o.spear) { v.line(P([[-30, 62], [46, 84]]), 2.1 * s); v.poly(P([[56, 87], [45, 86.6], [46.6, 81.4]]), WHITE); }
  v.line(P([[0, 74], [12, 66], [20, 72]]), 5.4 * s);
  head(v, L, s * 0.86, { helmet: true });
}

// ---------------------------------------------------------------- things
function torch(v, x, y, s) {
  v.line([[x - 2 * s, y + 8 * s], [x + 2 * s, y - 14 * s]], 3.4 * s);
  flame(v, x + 3 * s, y - 15 * s, s * 0.7);
}
function flame(v, x, y, s) {
  v.poly([[x - 9 * s, y], [x - 11 * s, y - 10 * s], [x - 5 * s, y - 17 * s], [x - 5 * s, y - 25 * s], [x + 1 * s, y - 34 * s], [x + 2 * s, y - 22 * s], [x + 7 * s, y - 24 * s], [x + 11 * s, y - 10 * s], [x + 8 * s, y]], WINE);
  v.poly([[x - 5 * s, y], [x - 5 * s, y - 8 * s], [x, y - 20 * s], [x + 5 * s, y - 8 * s], [x + 4 * s, y]], WHITE);
}
function column(v, x, top = 24, w = 9) {
  v.put(S.rect(x, (GROUND + top + 8) / 2, w, (GROUND - top - 8) / 2), [x - w, top, x + w, GROUND]);
  v.put(S.rect(x, top + 5, w + 5, 3), [x - w - 6, top, x + w + 6, top + 9]);
  v.put(S.rect(x, GROUND - 3, w + 4, 3), [x - w - 5, GROUND - 7, x + w + 5, GROUND]);
  for (const d of [-0.5, 0, 0.5]) v.line([[x + d * w, top + 12], [x + d * w, GROUND - 9]], 1, LINE);
}
function temple(v, x, w = 60, top = 28) {
  v.poly([[x - w, top + 20], [x, top], [x + w, top + 20]]);
  v.poly([[x - w * 0.66, top + 17], [x, top + 6], [x + w * 0.66, top + 17]], WINE);
  v.circle(x, top + 13, 3.4, WHITE);
  v.put(S.rect(x, top + 24, w, 3.4), [x - w, top + 20, x + w, top + 28]);
  for (let i = 0; i < 4; i++) {
    const cx = x - w * 0.8 + (i * w * 1.6) / 3;
    v.put(S.rect(cx, (top + 28 + GROUND - 8) / 2, 4.6, (GROUND - 8 - top - 28) / 2), [cx - 5, top + 27, cx + 5, GROUND - 7]);
    v.line([[cx, top + 32], [cx, GROUND - 11]], 1, LINE);
  }
  v.put(S.rect(x, GROUND - 6, w + 2, 2.4), [x - w - 3, GROUND - 9, x + w + 3, GROUND - 3]);
  v.put(S.rect(x, GROUND - 1.6, w + 8, 2), [x - w - 9, GROUND - 4, x + w + 9, GROUND]);
}
function altar(v, x, burning = true) {
  v.poly([[x - 15, GROUND], [x - 12, GROUND - 26], [x + 12, GROUND - 26], [x + 15, GROUND]]);
  v.put(S.rect(x, GROUND - 29, 17, 3.4), [x - 18, GROUND - 33, x + 18, GROUND - 25]);
  v.ring(x, GROUND - 13, 6, 1.4, LINE);
  if (burning) flame(v, x, GROUND - 32, 1);
}
function amphora(v, x, h = 40, y = GROUND, fallen = 0) {
  const s = h / 40, rot = ([a, b]) => [x + (a * Math.cos(fallen) - b * Math.sin(fallen)) * s, y - (a * Math.sin(fallen) + b * Math.cos(fallen)) * s - (fallen ? 9 * s : 0)];
  const R = (pts) => pts.map(rot);
  v.line(R([[-4, 34], [-11, 33], [-10, 24]]), 2 * s);
  v.line(R([[4, 34], [11, 33], [10, 24]]), 2 * s);
  v.poly(R([[-4, 0], [4, 0], [5, 3], [10, 12], [11, 21], [7, 28], [3.6, 31], [4, 38], [6, 40], [-6, 40], [-4, 38], [-3.6, 31], [-7, 28], [-11, 21], [-10, 12], [-5, 3]]));
  v.line(R([[-10, 20], [10, 20]]), 1.2 * s, LINE);
  v.line(R([[-9.6, 15], [9.6, 15]]), 2.4 * s, WINE);
}
function tree(v, x, h = 92, bare = false) {
  const y = GROUND;
  v.line([[x - 4, y], [x, y - h * 0.4], [x - 2, y - h * 0.72]], 5.6);
  const twigs = [[-34, 0.7], [-24, 0.92], [-6, 1.04], [16, 0.98], [32, 0.78], [26, 0.55], [-26, 0.52]];
  for (const [dx, k] of twigs) {
    v.line([[x - 1, y - h * 0.5], [x + dx * 0.5, y - h * (k - 0.1)], [x + dx, y - h * k]], 2.2);
    if (bare) continue;
    for (let i = 0; i < 9; i++) {
      const t = 0.25 + i * 0.09, side = i % 2 ? 1 : -1;
      const px = x + dx * t, py = y - h * (0.5 + (k - 0.5) * t), a = Math.atan2(-h * (k - 0.5), dx) + side * 0.9;
      const [ux, uy] = [Math.cos(a), Math.sin(a)];
      v.poly([[px, py], [px + ux * 5 - uy * 2.6, py + uy * 5 + ux * 2.6], [px + ux * 11, py + uy * 11], [px + ux * 5 + uy * 2.6, py + uy * 5 - ux * 2.6]]);
    }
  }
}
function wheat(v, x, h = 48, limp = 0) {
  v.line([[x, GROUND], [x + limp * 4, GROUND - h * 0.7], [x + 2 + limp * 14, GROUND - h + limp * 14]], 1.5);
  for (let i = 0; i < 5; i++) {
    const k = i * 3.6, cx = x + 2 + limp * (14 + i * 1.6), cy = GROUND - h + limp * (14 + i * 3) + (limp ? 0 : k);
    if (limp) { v.ellipse(cx, cy, 1.8, 2.6); continue; }
    v.ellipse(cx - 2.6, cy, 1.9, 3.2);
    v.ellipse(cx + 2.6, cy, 1.9, 3.2);
  }
}
function sun(v, x, y, r = 11) {
  v.circle(x, y, r, WINE);
  for (let i = 0; i < 12; i++) { const a = (i * Math.PI) / 6; v.line([[x + Math.cos(a) * (r + 3), y + Math.sin(a) * (r + 3)], [x + Math.cos(a) * (r + 8), y + Math.sin(a) * (r + 8)]], 2, WINE); }
}
function eagle(v, x, y, s = 1, f = 1) {
  const L = local(x, y, s, f), P = (pts) => L.all(pts);
  v.poly(P([[-4, 0], [-34, 20], [-46, 14], [-40, 10], [-44, 4], [-34, 3], [-36, -4], [-22, -4], [-8, -8]]));
  v.poly(P([[2, 2], [-6, 26], [4, 38], [8, 32], [14, 34], [14, 26], [20, 26], [16, 14], [12, 0]]));
  v.ellipse(...L.at([4, -3]), 15 * s, 6 * s);
  v.poly(P([[-8, -2], [-26, -12], [-22, -16], [-14, -13], [-6, -8]]));
  v.circle(...L.at([19, 1]), 5 * s);
  v.poly(P([[22, 4], [30, 0], [22, -2]]), WHITE);
  v.line(P([[-30, 14], [-10, 0]]), 1, LINE);
  v.line(P([[4, 30], [6, 4]]), 1, LINE);
}
function waves(v, y, x0 = 0, x1 = W, amp = 5) {
  v.put((px, py) => (y + Math.sin(px * 0.16) * amp * 0.5 - py), [x0, y - amp, x1, GROUND]);
  for (let x = x0 + 8; x < x1; x += 39) v.put(S.arc(x, y + 9, 6, 1.5, -Math.PI, 0.3), [x - 8, y, x + 8, y + 18], LINE);
}
function ship(v, x, o = {}) {
  const f = o.face || 1, s = o.scale || 1, L = local(x, o.y || GROUND - 8, s, f), P = (pts) => L.all(pts);
  v.line(P([[2, 14], [2, 92]]), 3.2 * s);
  v.poly(P([[-34, 84], [38, 84], [34, 60], [40, 40], [-36, 40], [-30, 60]]), o.sail || WHITE);
  for (const a of [-20, -4, 12, 28]) v.line(P([[a, 83], [a - 1, 41]]), 1.1, INK);
  v.line(P([[-38, 85], [42, 85]]), 2.6 * s);
  v.poly(P([[-78, 18], [-84, 40], [-92, 46], [-86, 50], [-76, 42], [-66, 26], [50, 24], [66, 30], [74, 44], [80, 44], [76, 24], [92, 14], [70, 8], [50, 0], [-50, 0], [-68, 6]]));
  v.line(P([[-66, 18], [70, 19]]), 1.4, LINE);
  v.circle(...L.at([64, 16]), 4.4 * s, WHITE);
  v.circle(...L.at([64.6, 16]), 1.8 * s);
  for (let i = 0; i < 9; i++) v.line(P([[-48 + i * 11, 12], [-56 + i * 11, -8]]), 1.8 * s);
  for (let i = 0; i < (o.men || 0); i++) {
    const [cx, cy] = L.at([-50 + i * 15 + (i > 2 ? 26 : 0), 27]);
    v.circle(cx, cy, 8.4 * s, CLAY); v.circle(cx, cy, 7.6 * s); v.circle(cx, cy, 2.4 * s, WHITE);
    v.circle(cx + 2, cy - 12 * s, 4.6 * s);
    v.line([[cx + 6, cy + 2], [cx + 12 * f, cy - 34 * s]], 1.5);
  }
}
function wall(v, x0, x1, top) {
  v.put(S.rect((x0 + x1) / 2, (top + GROUND) / 2, (x1 - x0) / 2, (GROUND - top) / 2), [x0, top, x1, GROUND]);
  for (let x = x0 + 5; x < x1; x += 14) v.put(S.rect(x, top - 4, 4.4, 5), [x - 5, top - 10, x + 5, top + 2]);
  for (let y = top + 9, r = 0; y < GROUND - 2; y += 11, r++) {
    v.line([[x0 + 1, y], [x1 - 1, y]], 0.9, LINE);
    for (let x = x0 + 8 + (r % 2) * 9; x < x1 - 2; x += 18) v.line([[x, y], [x, Math.min(GROUND, y + 11)]], 0.9, LINE);
  }
}
function coins(v, x, n = 9) {
  for (let i = 0; i < n; i++) {
    const row = i < 5 ? 0 : i < 8 ? 1 : 2, k = row === 0 ? i - 2 : row === 1 ? i - 6 : 0;
    v.ellipse(x + k * 9, GROUND - 4 - row * 6, 5.4, 3.6, WHITE);
    v.ring(x + k * 9, GROUND - 4 - row * 6, 2.4, 0.8);
  }
}
function chest(v, x, open = true) {
  v.put(S.rect(x, GROUND - 13, 24, 13, 2), [x - 25, GROUND - 27, x + 25, GROUND]);
  v.line([[x - 22, GROUND - 13], [x + 22, GROUND - 13]], 1.2, LINE);
  v.put(S.rect(x, GROUND - 13, 4, 4, 1), [x - 5, GROUND - 18, x + 5, GROUND - 8], WHITE);
  if (open) { v.poly([[x - 24, GROUND - 28], [x - 34, GROUND - 48], [x - 29, GROUND - 50], [x + 18, GROUND - 48], [x + 24, GROUND - 28]], WINE); for (const d of [-14, -5, 4, 13]) v.circle(x + d, GROUND - 28, 5, WHITE); }
}
function bier(v, x) {
  v.put(S.rect(x, GROUND - 34, 52, 3.4), [x - 53, GROUND - 38, x + 53, GROUND - 30]);
  for (const d of [-46, 46]) v.put(S.rect(x + d, GROUND - 17, 3.4, 17), [x + d - 4, GROUND - 35, x + d + 4, GROUND]);
  v.poly([[x - 40, GROUND - 38], [x - 32, GROUND - 52], [x + 20, GROUND - 53], [x + 44, GROUND - 44], [x + 48, GROUND - 38]], WHITE);
  for (const d of [-22, -8, 6, 20]) v.line([[x + d, GROUND - 52], [x + d + 7, GROUND - 39]], 1);
  v.circle(x - 42, GROUND - 47, 7);
  v.put(S.rect(x - 48, GROUND - 41, 8, 3, 2), [x - 57, GROUND - 45, x - 39, GROUND - 37], WINE);
}
function couch(v, x, o = {}) {
  const f = o.face || 1, L = local(x, GROUND, 1, f), P = (pts) => L.all(pts);
  v.poly(P([[-56, 30], [56, 30], [56, 36], [-56, 36]]));
  for (const a of [-52, 52]) v.poly(P([[a - 3, 0], [a + 3, 0], [a + 3, 32], [a - 3, 32]]));
  v.poly(P([[-54, 36], [-36, 36], [-38, 50], [-52, 52]]), WINE);
  v.poly(P([[-36, 38], [44, 37], [52, 40], [46, 48], [14, 52], [-6, 60], [-20, 74], [-34, 70], [-40, 48]]));
  for (const [a, b] of [[[-26, 66], [-8, 42]], [[-8, 58], [12, 40]], [[12, 51], [30, 40]]]) v.line(P([a, b]), 1, LINE);
  v.line(P([[-24, 68], [-8, 58], [6, 72]]), 5.4);
  v.put(S.inter(S.circle(...L.at([8, 80]), 7), (px, py) => GROUND - 80 - py), [x - 20, GROUND - 90, x + 20, GROUND - 70]);
  head(v, L, 1, { head: [-26, 88], wreath: true });
}
function trophy(v, x) {
  v.line([[x, GROUND], [x, 34]], 4);
  v.line([[x - 24, 58], [x + 24, 58]], 3.4);
  v.poly([[x - 12, 56], [x + 12, 56], [x + 9, 88], [x + 14, 100], [x - 14, 100], [x - 9, 88]]);
  v.line([[x - 8, 62], [x, 70], [x + 8, 62]], 1.2, LINE);
  v.circle(x, 40, 8);
  v.put(S.arc(x, 41, 13, 5, -Math.PI, 0), [x - 18, 22, x + 18, 44], WINE);
  v.circle(x + 26, 76, 13, CLAY); v.circle(x + 26, 76, 12); EMBLEMS.rays(v, x + 26, 76, 12);
  v.line([[x - 28, 104], [x - 20, 44]], 2); v.poly([[x - 19, 34], [x - 17, 46], [x - 23, 45]], WHITE);
}
function chariot(v, x, o = {}) {
  const f = o.face || 1;
  horse(v, x + f * 44, { ...o, y: GROUND, scale: 0.92, run: true, white: true });
  horse(v, x + f * 36, { ...o, y: GROUND, scale: 0.92, run: true });
  const L = local(x - f * 36, GROUND, 0.9, f), P = (pts) => L.all(pts);
  v.line(P([[0, 22], [58, 44]]), 3);
  v.poly(P([[-14, 24], [16, 24], [18, 50], [12, 54], [8, 34], [-14, 32]]));
  const D = local(x - f * 38, GROUND - 24, 0.84, f), Q = (pts) => D.all(pts);
  v.poly(Q([[-8, 79], [5, 80], [9, 70], [8, 30], [10, 4], [-10, 4], [-9, 40], [-11, 66]]), o.robe || WHITE);
  for (const a of [-5, 0, 5]) v.line(Q([[a, 60], [a * 1.2, 8]]), 1);
  v.line(Q([[2, 74], [16, 60], [32, 62]]), 5);
  v.line(Q([[32, 62], [92, 74]]), 1.1);
  head(v, D, 0.84, { beard: false });
  const [cx, cy] = L.at([0, 18]);
  v.circle(cx, cy, 17.6, CLAY, 0.7); v.ring(cx, cy, 15.4, 3.4);
  for (let i = 0; i < 4; i++) { const a = (i * Math.PI) / 4 + 0.3; v.line([[cx - Math.cos(a) * 14, cy - Math.sin(a) * 14], [cx + Math.cos(a) * 14, cy + Math.sin(a) * 14]], 2); }
}

// ---------------------------------------------------------------- scenes
const talk = [[14, 68], [26, 82]], show = [[14, 64], [28, 66]], pray = [[13, 80], [20, 104]], pray2 = [[8, 86], [12, 108]], rest = [[12, 58], [16, 46]];
const thrust = { arm: [[-14, 82], [-4, 94]], spear: [[-44, 98], [50, 86]] };
const SCENES = {
  council(v) {
    column(v, 34); column(v, 578);
    seated(v, 96, { arm: talk, wreath: true }); seated(v, 158, { arm: rest, robe: WHITE });
    citizen(v, 226, { arm: [[13, 62], [12, 50]], staff: 15 });
    citizen(v, 306, { arm: [[16, 80], [32, 96]], arm2: [[-16, 62], [-22, 48]], wreath: true, scale: 1.04 });
    citizen(v, 386, { face: -1, arm: talk, robe: WHITE });
    seated(v, 458, { face: -1, arm: rest }); seated(v, 520, { face: -1, arm: talk, staff: 18 });
  },
  envoys(v) {
    column(v, 30); column(v, 582);
    seated(v, 104, { throne: true, arm: show, staff: 24, wreath: true, scale: 1.02 });
    warrior(v, 52, { stride: 0.1, shield: [6, 56], spear: [[14, 0], [14, 98]], emblem: 'moon' });
    citizen(v, 222, { face: -1, arm: show, scroll: true, wreath: true });
    citizen(v, 290, { face: -1, arm: [[14, 58], [18, 46]], staff: 18, robe: WHITE });
    horse(v, 384, { face: -1 });
    citizen(v, 470, { face: -1, arm: rest, sack: true });
    amphora(v, 520, 44); amphora(v, 546, 34);
  },
  feast(v) {
    column(v, 26); column(v, 586);
    couch(v, 126); couch(v, 486, { face: -1 });
    citizen(v, 250, { woman: true, arm: [[14, 74], [24, 84]], robe: WHITE, beard: false });
    v.line([[272, GROUND - 87], [300, GROUND - 80]], 2.6); v.line([[272, GROUND - 87], [299, GROUND - 90]], 2.6);  // double flute
    amphora(v, 318, 52);
    citizen(v, 376, { woman: true, face: -1, arm: [[12, 66], [22, 72]], cup: true, robe: WINE });
  },
  duel(v) {
    warrior(v, 238, { ...thrust, shield: [16, 62], emblem: 'rays', stride: 1.3, cloak: true, scale: 1.05 });
    warrior(v, 374, { ...thrust, face: -1, shield: [16, 62], emblem: 'bull', stride: 1.3, crest: WHITE, scale: 1.05 });
    citizen(v, 110, { arm: pray, staff: 16 }); citizen(v, 60, { arm: talk, robe: WHITE });
    citizen(v, 502, { face: -1, arm: talk, wreath: true }); citizen(v, 554, { face: -1, arm: pray, robe: WHITE });
  },
  omen(v) {
    temple(v, 92, 66, 24);
    altar(v, 236);
    citizen(v, 292, { face: -1, arm: pray, arm2: pray2, wreath: true, robe: WHITE });
    eagle(v, 404, 62, 1.1, -1);
    citizen(v, 484, { face: -1, arm: [[14, 80], [28, 92]] }); citizen(v, 536, { face: -1, arm: rest, woman: true });
    tree(v, 584, 84);
  },
  harvest(v) {
    sun(v, 306, 48, 13);
    tree(v, 44, 100);
    for (let i = 0; i < 13; i++) wheat(v, 380 + i * 17, 52 + (i * 7) % 11);
    citizen(v, 348, { arm: [[16, 58], [30, 50]], beard: true });
    v.put(S.arc(388, GROUND - 56, 12, 2.4, -Math.PI * 0.9, 0.3), [374, GROUND - 72, 404, GROUND - 40], WHITE);  // sickle
    citizen(v, 122, { sack: true, arm: rest }); citizen(v, 186, { woman: true, arm: show, robe: WHITE });
    amphora(v, 232, 42); amphora(v, 258, 52);
  },
  famine(v) {
    tree(v, 60, 96, true);
    for (let i = 0; i < 8; i++) wheat(v, 408 + i * 24, 42, i % 2 ? 1 : 0.8);
    seated(v, 150, { ground: true, bow: true, arm: [[14, 60], [18, 74]] });
    seated(v, 222, { ground: true, bow: true, woman: true, arm: [[14, 58], [22, 50]], robe: WHITE });
    citizen(v, 300, { arm: [[13, 82], [6, 98]], staff: 20 });
    amphora(v, 356, 44, GROUND, 1.45);
  },
  veterans(v) {
    for (let i = 0; i < 7; i++) warrior(v, 70 + i * 78, { stride: 0.55, shield: [8, 58], emblem: ['rays', 'bull', 'moon', 'bars', 'dot'][i % 5], spear: [[-14, 30], [8, 112]], crest: i % 2 ? WHITE : WINE, r: 18 });
  },
  loot(v) {
    warrior(v, 68, { stride: 0.6, shield: [8, 56], emblem: 'bars', spear: [[-12, 30], [6, 110]] });
    citizen(v, 146, { sack: true, arm: rest }); 
    chest(v, 232); coins(v, 292); amphora(v, 334, 50); amphora(v, 362, 38);
    citizen(v, 420, { face: -1, arm: show, wreath: true, robe: WHITE }); citizen(v, 480, { face: -1, arm: talk, staff: 18 });
    warrior(v, 552, { face: -1, stride: 0.3, shield: [8, 56], emblem: 'moon', spear: [[13, 0], [13, 104]] });
  },
  coins(v) {
    column(v, 30); column(v, 582);
    v.put(S.rect(306, GROUND - 32, 74, 3.4), [230, GROUND - 37, 382, GROUND - 27]);
    for (const x of [242, 370]) v.put(S.rect(x, GROUND - 15, 3.6, 15), [x - 4, GROUND - 31, x + 4, GROUND]);
    // scales
    v.line([[306, GROUND - 34], [306, GROUND - 92]], 3); v.line([[274, GROUND - 84], [338, GROUND - 92]], 2.4);
    for (const [x, y] of [[274, GROUND - 58], [338, GROUND - 66]]) { v.line([[x, y - 26], [x - 11, y]], 1.2); v.line([[x, y - 26], [x + 11, y]], 1.2); v.put(S.inter(S.circle(x, y - 3, 13), (px, py) => y - py), [x - 14, y - 2, x + 14, y + 12]); v.ellipse(x, y - 2, 7, 3, WHITE); }
    for (const x of [250, 262, 350, 362]) v.ellipse(x, GROUND - 38, 5.4, 3.4, WHITE);
    citizen(v, 196, { arm: show, wreath: true }); citizen(v, 416, { face: -1, arm: show, robe: WHITE });
    citizen(v, 124, { arm: talk, staff: 16 }); citizen(v, 482, { face: -1, arm: [[14, 82], [10, 98]] });
    amphora(v, 76, 40); chest(v, 540, false);
  },
  sage(v) {
    tree(v, 318, 108);
    seated(v, 234, { arm: talk, staff: 28, wreath: true, scale: 1.04 });
    seated(v, 372, { face: -1, ground: true, arm: [[14, 60], [22, 66]], beard: false });
    seated(v, 430, { face: -1, ground: true, arm: [[14, 56], [18, 72]], robe: WHITE });
    citizen(v, 496, { face: -1, arm: talk }); citizen(v, 550, { face: -1, arm: rest, staff: 18, robe: WHITE });
    column(v, 60); citizen(v, 128, { arm: [[12, 60], [14, 74]], scroll: true });
  },
  mourning(v) {
    column(v, 34); column(v, 578);
    bier(v, 306);
    for (const [x, f, w] of [[104, 1, false], [158, 1, true], [214, 1, true], [398, -1, true], [452, -1, true], [508, -1, false]])
      citizen(v, x, { face: f, woman: w, arm: w ? [[12, 86], [2, 100]] : [[15, 82], [28, 96]], arm2: w ? [[-12, 88], [-2, 101]] : null, robe: w ? WHITE : WINE });
  },
  games(v) {
    column(v, 26); column(v, 586);
    chariot(v, 166); chariot(v, 366);
    citizen(v, 512, { face: -1, arm: [[15, 82], [28, 98]], wreath: true, robe: WHITE });
    v.ring(480, 28, 7, 3, WHITE);
  },
  raid(v) {
    ship(v, 160, { men: 6, sail: WINE, y: GROUND - 16 });
    ship(v, 452, { face: 1, y: GROUND - 14, scale: 0.86 });
    waves(v, GROUND - 14);
  },
  works(v) {
    waves(v, GROUND - 12, 420, W);
    ship(v, 520, { scale: 0.7, y: GROUND - 13 });
    v.poly([[230, GROUND], [262, GROUND - 26], [300, GROUND - 30], [340, GROUND - 22], [372, GROUND - 26], [424, GROUND]]);
    for (const [x, f, up] of [[92, 1, 1], [192, 1, 0], [404, -1, 1]]) {
      const hand2 = up ? [16, 104] : [30, 56];
      citizen(v, x, { face: f, arm: [up ? [16, 88] : [18, 64], hand2], beard: true });
      const L = local(x, GROUND, 1.02, f);
      v.line(L.all(up ? [[2, 112], [30, 96]] : [[12, 74], [46, 36]]), 2.6);
      v.put(S.arc(...L.at(up ? [31, 95] : [47, 35]), 10, 3.4, up ? -1.2 : 0, up ? 1.4 : 2.4), [x - 90, 0, x + 90, GROUND], WHITE);
    }
    citizen(v, 292, { y: GROUND - 28, scale: 0.92, arm: show, scroll: true, wreath: true });
  },
  revolt(v) {
    wall(v, 452, 612, 66);
    flame(v, 476, 58, 1.1); flame(v, 530, 58, 1.4); flame(v, 582, 58, 1);
    for (const [x, o] of [[56, { torch: true, arm: [[16, 80], [26, 92]] }], [116, { arm: [[16, 84], [22, 102]], robe: WHITE }], [176, { torch: true, arm: [[16, 78], [28, 88]] }], [238, { arm: [[14, 84], [28, 96]], staff: 28 }], [300, { torch: true, arm: [[16, 82], [26, 96]], robe: WHITE }]]) citizen(v, x, o);
    warrior(v, 402, { face: -1, ...thrust, shield: [16, 60], emblem: 'dot', stride: 1 });
  },
  dagger(v) {
    column(v, 40); column(v, 196); column(v, 416); column(v, 572);
    citizen(v, 246, { arm: [[16, 78], [28, 86]], dagger: true, beard: false, robe: INK });
    citizen(v, 332, { arm: [[13, 62], [22, 70]], scroll: true, wreath: true, robe: WHITE });
    citizen(v, 486, { face: -1, arm: [[13, 80], [8, 96]], woman: true });
    citizen(v, 116, { arm: [[13, 62], [14, 50]], dagger: true, beard: false, robe: INK });
  },
  wedding(v) {
    temple(v, 548, 54, 28);
    citizen(v, 60, { arm: [[16, 80], [26, 92]], torch: true }); citizen(v, 122, { woman: true, arm: show, robe: WHITE });
    citizen(v, 238, { arm: [[16, 64], [30, 66]], wreath: true });
    citizen(v, 306, { face: -1, woman: true, arm: [[16, 64], [30, 66]], robe: WHITE, wreath: WINE });
    citizen(v, 384, { face: -1, arm: [[16, 80], [26, 92]], torch: true, wreath: true }); citizen(v, 444, { face: -1, arm: show, cup: true });
    amphora(v, 180, 38);
  },
  victory(v) {
    trophy(v, 306);
    warrior(v, 214, { stride: 0.7, arm: [[14, 84], [26, 98]], sword: [8, 26], shield: [-10, 54], emblem: 'rays', cloak: true });
    warrior(v, 400, { face: -1, stride: 0.7, arm: [[14, 84], [26, 98]], sword: [8, 26], shield: [-10, 54], emblem: 'moon', cloak: true, crest: WHITE });
    rider(v, 90, { spear: true }); rider(v, 524, { face: -1, spear: true });
  },
  defeat(v) {
    tree(v, 46, 96, true);
    warrior(v, 128, { face: -1, stride: 1.3, arm: [[-10, 66], [-18, 54]], shield: [-12, 60], emblem: 'dot' });
    warrior(v, 196, { face: -1, stride: 1.2, arm: [[12, 64], [16, 50]], cloak: true });
    // the fallen
    v.poly([[262, GROUND - 2], [276, GROUND - 14], [318, GROUND - 17], [336, GROUND - 10], [380, GROUND - 8], [380, GROUND - 2]]);
    v.circle(256, GROUND - 9, 8); v.put(S.arc(256, GROUND - 9, 12, 4, Math.PI * 0.6, Math.PI * 1.5), [238, GROUND - 24, 262, GROUND], WINE);
    v.circle(330, GROUND - 14, 15, CLAY); v.ellipse(330, GROUND - 13, 15, 12); v.circle(330, GROUND - 13, 4, WHITE);
    v.line([[286, GROUND - 6], [300, GROUND - 62]], 2.2); v.line([[300, GROUND - 62], [316, GROUND - 56]], 2.2);
    rider(v, 448, { face: -1, spear: true, run: true });
    warrior(v, 542, { face: -1, ...thrust, shield: [16, 62], emblem: 'bull', stride: 1.2, crest: WHITE });
  },
  battle(v) {
    rider(v, 72, { spear: true, run: true });
    warrior(v, 176, { ...thrust, shield: [16, 62], emblem: 'rays', stride: 1.1 });
    warrior(v, 254, { ...thrust, shield: [16, 62], emblem: 'bars', stride: 1.2, crest: WHITE });
    warrior(v, 362, { ...thrust, face: -1, shield: [16, 62], emblem: 'bull', stride: 1.2 });
    warrior(v, 440, { ...thrust, face: -1, shield: [16, 62], emblem: 'moon', stride: 1.1, crest: WHITE });
    rider(v, 544, { face: -1, spear: true, run: true });
  },
};

// a dense shield wall walking right, two riders behind
function march(v) {
  rider(v, 90, { spear: true });
  rider(v, 174, { spear: true, white: true });
  const emblems = ['rays', 'bull', 'moon', 'bars', 'dot'];
  const crests = [WINE, WHITE, WINE, WINE, WHITE, WINE, WHITE, WINE, WHITE];
  const strides = [0.9, 0.45, 0.75, 0.3, 1.0, 0.55, 0.8, 0.35, 0.95];
  for (let i = 0; i < 9; i++) warrior(v, 258 + i * 37, { stride: strides[i], shield: [9, 58], r: 18, emblem: emblems[i % 5], crest: crests[i], spear: [[-14, 30], [8, 112]] });
}

const JOBS = {};
for (const n of ['battle', 'veterans', 'duel', 'victory', 'council', 'wedding']) JOBS['frieze_' + n] = () => { const v = new Vase(); SCENES[n](v); return v.frame().img; };
for (const n of ['battle', 'veterans']) JOBS['figs_' + n] = () => { const v = new Vase(true); SCENES[n](v); return v.img; };
JOBS.march = () => { const v = new Vase(true); march(v); return v.img; };

fs.mkdirSync(OUT, { recursive: true });
const job = process.argv[2];
if (job) { JOBS[job]().save(path.join(OUT, job + '.png')); console.log(job); }
else for (const n of Object.keys(JOBS)) fork(__filename, [n]).on('exit', (c) => { if (c) process.exitCode = 1; });
