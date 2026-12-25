#!/usr/bin/env node
// Renders the Roman eagle emblem (the same signed-distance shape as emblem_rome.png in the
// Defold UI kit) at 512x512 for the circular ASO corner medal.
//   node tools/screenshots/gen_emblems.js
const fs = require('fs');
const path = require('path');
const { Img, S, cov1, hex, mix } = require('../art/canvas.js');

const OUT = path.join(__dirname, 'assets');
fs.mkdirSync(OUT, { recursive: true });

const wing = S.union(
  S.poly([[30, 26], [8, 10], [3, 18], [10, 22], [5, 27], [13, 29], [9, 35], [17, 35], [15, 41], [23, 38], [30, 42]]),
  S.line(8, 11, 28, 27, 4)
);
const mirror = (fn) => (x, y) => fn(64 - x, y);
const eagle = S.union(
  wing, mirror(wing), S.ellipse(32, 34, 7.5, 14), S.circle(32, 16, 5.5),
  S.poly([[34, 13], [42, 17], [35, 20]]), S.poly([[26, 44], [38, 44], [42, 58], [32, 53], [22, 58]]),
  S.line(27, 46, 22, 52, 3), S.line(37, 46, 42, 52, 3)
);

const SIZE = 512;
const img = new Img(SIZE, SIZE);
const sc = SIZE / 64;
const cov = (x, y) => Math.max(0, Math.min(1, 0.5 - eagle(x / sc, y / sc) * sc));
const top = hex('#fff7df'), bot = hex('#e0b46c');
img.paint(cov, (x, y) => mix(top, bot, Math.max(0, Math.min(1, y / SIZE))));
img.save(path.join(OUT, 'emblem_rome_512.png'));
console.log('wrote', path.relative(process.cwd(), path.join(OUT, 'emblem_rome_512.png')));
