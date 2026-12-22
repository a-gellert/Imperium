// canvas.js — drawing helpers of the art generators: noise, colours, an RGBA float image with an
// "over" brush and signed distance shapes (negative inside). No dependencies besides png.js.
'use strict';
const { write } = require('./png.js');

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

module.exports = { clamp, smooth, hex, mix, rng, hash2, vnoise, fbm, Img, S, cov1 };
