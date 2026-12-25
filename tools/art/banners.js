// banners.js — the standards of the peoples: six cuts of cloth, each with its own pole and hem, and six
// patterns for the second colour of a state. A standard is three pictures laid on each other: the cloth and
// the pattern are white and take their colours in the client, the rim (pole, hem, medallion) keeps its own.
//   banner_<cut>, banner_<cut>_rim, banner_<cut>_<pattern>   72x108, over a regiment in battle
//   token_<cut>,  token_<cut>_rim,  token_<cut>_<pattern>    60x80, an army on the map and everywhere in the windows
// The middle of every cloth stays plain: the arms of the state or the sign of the troops lie there.
'use strict';
const { clamp, smooth, hex, mix, hash2, vnoise, Img, S, cov1 } = require('./canvas.js');

const GOLD = hex('#f0cd88'), GOLD_LOW = hex('#8f6428'), INK = [22, 14, 9];
const PATTERNS = ['bars', 'base', 'border', 'corners', 'zigzag', 'stripes'];

// Where the parts of a standard lie. l, r: sides of the cloth; top: the crossbar; hem: where the hem begins.
const SIZES = {
  banner: { w: 72, h: 108, l: 10, r: 62, top: 25, hem: 88, low: 101, medal: [36, 26, 16.5] },
  token: { w: 60, h: 80, l: 10, r: 50, top: 14, hem: 66, low: 78 },
};

const range = (n, fn) => Array.from({ length: n }, (_, i) => fn(i));
const gild = (g) => (x, y) => mix(GOLD, GOLD_LOW, clamp((y - g.top + 14) / (g.low - g.top + 14), 0, 1));

// ------------------------------------------------------------------ cuts
// Each gives the outline of the cloth and a painter of its metal and wool.
const CUTS = {
  // Italy: a square cloth on a crossbar, a golden fringe, a spearhead over it.
  vexillum: {
    cloth: (g) => [[g.l, g.top], [g.r, g.top], [g.r, g.hem + 3], [g.l, g.hem + 3]],
    rim(img, g, ink, gold) {
      for (let x = g.l + 2; x <= g.r - 1; x += 4) ink(S.line(x, g.hem + 3, x, g.low - 2 - (Math.round(x) % 8 === 0 ? 2 : 0), 2.4), gold);
      ink(S.rect((g.l + g.r) / 2, g.hem + 3, (g.r - g.l) / 2, 1.7, 0.6), gold);
      const c = g.w / 2;
      ink(S.poly([[c, 0.8], [c + 4.6, g.top * 0.3 + 2], [c, g.top * 0.62 + 2], [c - 4.6, g.top * 0.3 + 2]]), gold);
    },
  },
  // Hellas: a swallow tail with a running key along the hem, a rayed sun over it.
  pennon: {
    cloth: (g) => [[g.l, g.top], [g.r, g.top], [g.r, g.low], [g.w / 2, g.hem - 1], [g.l, g.low]],
    rim(img, g, ink, gold) {
      const c = g.w / 2, y = g.top * 0.4;
      for (const a of range(8, (i) => (i * Math.PI) / 4)) ink(S.line(c, y, c + Math.cos(a) * 6.4, y + Math.sin(a) * 6.4, 1.7), gold);
      ink(S.circle(c, y, 3.2), gold);
      ink(S.line(g.l + 2, g.low - 3, c, g.hem - 4.5, 1.6), gold);
      ink(S.line(g.r - 2, g.low - 3, c, g.hem - 4.5, 1.6), gold);
    },
  },
  // The north and the west: a hide with a torn edge between two horns.
  hide: {
    cloth: (g) => {
      const pts = [[g.l + 1, g.top], [g.r - 1, g.top], [g.r, g.top + 14], [g.r - 1.6, g.hem - 14]];
      const teeth = 9;
      for (let i = 0; i <= teeth; i++) {
        const x = g.r - ((g.r - g.l) * i) / teeth;
        pts.push([x, i % 2 === 0 ? g.hem - 4 + hash2(i, 3, 7) * 5 : g.low - hash2(i, 5, 7) * 6]);
      }
      pts.push([g.l + 1.6, g.hem - 14], [g.l, g.top + 14]);
      return pts;
    },
    rim(img, g, ink) {
      const c = g.w / 2, bone = (x, y) => mix(hex('#f4e8cc'), hex('#a98a5c'), y / g.top);
      for (const s of [-1, 1]) {
        ink(S.union(S.line(c + s * 2, g.top - 2, c + s * 9, g.top - 5, 4), S.line(c + s * 9, g.top - 5, c + s * 12.5, g.top * 0.12 + 1, 2.6)), bone);
        for (const y of [0.32, 0.62]) img.paint(cov1(S.line(s < 0 ? g.l - 1 : g.r - 3, g.top + (g.hem - g.top) * y, s < 0 ? g.l + 3 : g.r + 1, g.top + (g.hem - g.top) * y, 1.5)), hex('#d8bd8a'));
      }
    },
  },
  // The steppe and the Danube: a long tongue with horsetails at its sides, a crescent over it.
  tongue: {
    cloth: (g) => [[g.l, g.top], [g.r, g.top], [g.r - 1, g.hem - 14], [g.w / 2 + 9, g.hem + 1], [g.w / 2, g.low], [g.w / 2 - 9, g.hem + 1], [g.l + 1, g.hem - 14]],
    rim(img, g, ink, gold) {
      const c = g.w / 2;
      for (const s of [-1, 1]) {
        const x = s < 0 ? g.l - 3.5 : g.r + 3.5;
        ink(S.poly([[x - 1.5, g.top], [x + 1.5, g.top], [x + 3.4, g.top + 22], [x + 1, g.top + 31], [x - 1.4, g.top + 26], [x - 3.2, g.top + 20]]), (px, py) => mix(hex('#7a4a2a'), hex('#3a2014'), vnoise(px * 1.4, py * 0.18, 5)));
        ink(S.rect(x, g.top + 4, 2.4, 1.6, 0.6), gold);
      }
      ink(S.sub(S.circle(c, g.top * 0.42, 6.6), S.circle(c, g.top * 0.42 - 3.4, 5.6)), gold);
      ink(S.circle(c, g.top * 0.42 - 2.4, 1.9), gold);
    },
  },
  // Iran, Armenia, Anatolia: a hem of round lobes with tassels, a winged disc over it.
  lobes: {
    cloth: (g) => {
      const pts = [[g.l, g.top], [g.r, g.top]], r = (g.r - g.l) / 6;
      for (let k = 2; k >= 0; k--) {
        const cx = g.l + r + k * 2 * r;
        for (let i = k === 2 ? 0 : 1; i <= 8; i++) pts.push([cx + Math.cos((i * Math.PI) / 8) * r, g.hem - 2 + Math.sin((i * Math.PI) / 8) * r]);
      }
      return pts;
    },
    rim(img, g, ink, gold) {
      const c = g.w / 2, r = (g.r - g.l) / 6, y = g.top * 0.42;
      for (let k = 0; k < 3; k++) ink(S.union(S.circle(g.l + r + k * 2 * r, g.hem - 2 + r, 1.8), S.line(g.l + r + k * 2 * r, g.hem + r, g.l + r + k * 2 * r, g.low - 0.6, 2.2)), gold);
      for (const s of [-1, 1]) ink(S.poly([[c, y - 2], [c + s * 13, y - 4.4], [c + s * 11, y - 0.6], [c + s * 8, y + 1.6], [c, y + 2.4]]), gold);
      ink(S.circle(c, y, 3.6), gold);
    },
  },
  // Carthage, the Moors, Arabia: a cloth running to a point with beads, the disc and the crescent over it.
  point: {
    cloth: (g) => [[g.l, g.top], [g.r, g.top], [g.r, g.hem - 12], [g.w / 2, g.low - 2], [g.l, g.hem - 12]],
    rim(img, g, ink, gold) {
      const c = g.w / 2, y = g.top * 0.52;
      for (let i = 0; i <= 4; i++) for (const s of [-1, 1]) {
        const k = i / 4;
        ink(S.circle(c + s * ((g.r - g.l) / 2) * (1 - k), g.hem - 12 + (g.low - 2 - g.hem + 12) * k, i === 4 ? 2.4 : 1.7), gold);
      }
      ink(S.sub(S.circle(c, y - 1, 6.2), S.circle(c, y - 4.6, 5.8)), gold);
      ink(S.circle(c, y - 4.2, 2.5), gold);
    },
  },
};

// ------------------------------------------------------------------ patterns
// Signed distance of the second colour; it keeps to the edges.
function pattern(kind, g) {
  const c = g.w / 2, h = g.low - g.top;
  switch (kind) {
    case 'bars': return S.union(S.rect(g.l + 4.5, g.top + h / 2, 3, h), S.rect(g.r - 4.5, g.top + h / 2, 3, h));
    case 'base': return S.rect(c, g.low, g.w, g.low - g.hem + 11);
    case 'border': return (x, y) => Math.abs(S.rect(c, (g.top + g.hem) / 2, (g.r - g.l) / 2 - 5, (g.hem - g.top) / 2 - 4)(x, y)) - 1.3;
    case 'corners': return S.union(S.poly([[g.l - 2, g.hem - 20], [c, g.low + 14], [g.l - 2, g.low + 14]]), S.poly([[g.r + 2, g.hem - 20], [c, g.low + 14], [g.r + 2, g.low + 14]]),
      S.poly([[g.l - 2, g.top - 2], [g.l + 13, g.top - 2], [g.l - 2, g.top + 13]]), S.poly([[g.r + 2, g.top - 2], [g.r - 13, g.top - 2], [g.r + 2, g.top + 13]]));
    case 'zigzag': return S.union(...range(6, (i) => {
      const step = (g.r - g.l + 4) / 6, x = g.l - 2 + step * i, y = g.hem - 5;
      return S.poly([[x, y + 5], [x + step / 2, y - 5], [x + step, y + 5], [x + step, y + 9.5], [x + step / 2, y - 0.5], [x, y + 9.5]]);
    }));
    default: return S.union(S.rect(c, g.hem - 6, g.w, 2), S.rect(c, g.hem + 1, g.w, 2), S.rect(c, g.top + 5, g.w, 2));
  }
}

// ------------------------------------------------------------------ pictures
// The cloth hangs in folds from the bar: they open towards the hem.
const folds = (g, dark) => (x, y) => {
  const down = clamp((y - g.top) / (g.hem - g.top), 0, 1), u = (x - g.w / 2) / (g.r - g.l);
  const wave = Math.sin(u * 15 + Math.sin(down * 2.2) * 0.9) * (0.35 + 0.65 * down);
  const v = 1 - dark * (0.10 + 0.13 * down) + wave * 0.085 - 0.22 * smooth(0.42, 0.5, Math.abs(u)) + (vnoise(x * 0.9, y * 0.9, 11) - 0.5) * 0.05
    - 0.3 * (1 - smooth(0, 5, y - g.top));
  const k = 255 * clamp(v, 0, 1);
  return [k, k, k];
};

function rim(size, cut) {
  const g = SIZES[size], img = new Img(g.w, g.h), cloth = S.poly(CUTS[cut].cloth(g)), gold = gild(g);
  const ink = (shape, col) => {
    img.paint(cov1((x, y) => shape(x, y) - 1.2), INK, 0.95);
    img.paint(cov1(shape), col);
  };
  img.paint(cov1((x, y) => Math.abs(cloth(x, y)) - 0.9), INK, 0.92);
  CUTS[cut].rim(img, g, ink, gold);
  const wood = cut === 'hide' || cut === 'tongue';
  ink(S.rect(g.w / 2, g.top, (g.r - g.l) / 2 + 4, 1.9, 1.4), wood ? (x, y) => mix(hex('#a9743f'), hex('#5c3a1c'), clamp((y - g.top + 2) / 4, 0, 1)) : gold);
  for (const x of [g.l - 5, g.r + 5]) ink(S.circle(x, g.top, 2.5), wood ? hex('#d8bd8a') : gold);
  if (g.medal) {
    const [cx, cy, r] = g.medal;  // the arms of the state lie on dark bronze
    img.paint(cov1(S.circle(cx, cy, r + 1.6)), INK);
    img.paint(cov1(S.circle(cx, cy, r + 0.4)), (x, y) => mix(GOLD, GOLD_LOW, clamp((x - cx + y - cy) / (r * 2) + 0.5, 0, 1)));
    img.paint(cov1(S.circle(cx, cy, r - 2.2)), (x, y) => mix(hex('#5b2f1c'), hex('#2a140c'), clamp(Math.hypot(x - cx + 4, y - cy + 5) / r, 0, 1)));
  } else {
    // a dark band for the number of men; the map writes it there
    img.paint((x, y) => cov1(S.rect(g.w / 2, 59.5, (g.r - g.l) / 2 - 1, 7, 1))(x, y) * cov1(cloth)(x, y), INK, 0.8);
  }
  return img;
}

function pictures() {
  const out = {};
  for (const [size, g] of Object.entries(SIZES)) {
    for (const cut of Object.keys(CUTS)) {
      const cloth = cov1(S.poly(CUTS[cut].cloth(g)));
      out[`${size}_${cut}`] = () => new Img(g.w, g.h).paint(cloth, folds(g, 1));
      out[`${size}_${cut}_rim`] = () => rim(size, cut);
      for (const kind of PATTERNS) {
        const cov = cov1(pattern(kind, g));
        out[`${size}_${cut}_${kind}`] = () => new Img(g.w, g.h).paint((x, y) => cloth(x, y) * cov(x, y), folds(g, 0.8));
      }
    }
  }
  return out;
}

module.exports = { pictures, CUTS: Object.keys(CUTS), PATTERNS };
