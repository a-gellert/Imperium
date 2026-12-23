// Original painted masters. Names follow the four rows in each sheet, left to right.
'use strict';
const path = require('path');
const { decode } = require('./png');
const { Img, S, cov1, hex, mix } = require('./canvas');

const sheets = {
  resources: [
    'gold', 'grain', 'recruits', 'influence',
    'glory', 'war', 'claim', 'realm',
    'reform', 'law', 'piety', 'trade',
    'tax', 'prosperity', 'peace', 'alliance',
  ],
  campaign: [
    'capital', 'city', 'fort', 'walls',
    'siege', 'famine', 'occupied', 'embassy',
    'battle', 'diplomacy', 'march', 'supplied',
    'hourglass', 'save', 'tutorial', 'globe',
  ],
  buildings: [
    'workshop', 'port', 'roads', 'aqueduct',
    'theatre', 'academy', 'temple', 'farm',
    'market', 'barracks', 'temple_jupiter', 'temple_mars',
    'temple_ceres', 'temple_mercury', 'temple_minerva', 'engineers',
  ],
  infantry: [
    'militia', 'spearmen', 'swordsmen', 'heavy_infantry',
    'slingers', 'archers', 'light_infantry', 'pikemen',
    'javelineers', 'bodyguard', 'hastati', 'principes',
    'triarii', 'velites', 'hoplites', 'peltasts',
  ],
  auxiliaries: [
    'light_cavalry', 'shock_cavalry', 'horse_archers', 'noble_cavalry',
    'numidian_cavalry', 'war_elephants', 'chariots', 'war_dogs',
    'ballista', 'mountain_infantry', 'samnite_warriors', 'gaesatae',
    'cretan_archers', 'balearic_slingers', 'iberian_swordsmen', 'scythian_archers',
  ],
};

// Keep transparent edges clean when reducing a 128px master to a 64px sprite.
function sprite({ w, data }, slot) {
  const x0 = slot % 4 * 128, y0 = Math.floor(slot / 4) * 128;
  const icon = new Img(64, 64);
  for (let y = 0; y < 64; y++) {
    for (let x = 0; x < 64; x++) {
      const offset = ((y0 + 2 * y) * w + x0 + 2 * x) * 4;
      const dst = (y * 64 + x) * 4;
      let alpha = 0;
      for (const src of [offset, offset + 4, offset + w * 4, offset + w * 4 + 4]) {
        const a = data[src + 3];
        alpha += a;
        for (let c = 0; c < 3; c++) icon.d[dst + c] += a * data[src + c];
      }
      if (alpha) {
        for (let c = 0; c < 3; c++) icon.d[dst + c] /= alpha;
        icon.d[dst + 3] = alpha / 1020;
      }
    }
  }
  return icon;
}

// The three navigation marks need to stay recognizable at 16px.
function control(shape, light, dark) {
  const top = hex(light), bottom = hex(dark);
  return new Img(64, 64)
    .paint(cov1((x, y) => shape(x, y - 1) - 3), hex('#321c12'))
    .paint(cov1(shape), hex('#ffe5a0'))
    .paint(cov1((x, y) => shape(x, y - 1) + 1.5), (x, y) => mix(top, bottom, y / 64));
}

module.exports = function icons() {
  const result = {};
  for (const [sheet, keys] of Object.entries(sheets)) {
    const source = decode(path.join(__dirname, 'icons', sheet + '.png'));
    if (source.w !== 512 || source.h !== 512 || keys.length !== 16) throw Error('Invalid sheet: ' + sheet);
    keys.forEach((key, i) => {
      if (result[key]) throw Error('Duplicate icon: ' + key);
      result[key] = sprite(source, i);
    });
  }
  // troops of Hellas share the paintings of their kind
  const kin = { spartiates: 'triarii', sacred_band: 'principes', argive_thousand: 'triarii', marines: 'velites', thessalian_cavalry: 'noble_cavalry', companions: 'noble_cavalry',
    phalangites: 'pikemen', rhodian_slingers: 'balearic_slingers', thracian_peltasts: 'peltasts',
    cataphracts: 'shock_cavalry', falxmen: 'gaesatae', frame_spears: 'spearmen', libyan_spears: 'triarii', camel_archers: 'horse_archers', persian_bows: 'archers' };
  for (const [key, from] of Object.entries(kin)) result[key] = result[from];
  result.check = control(S.union(S.line(10, 33, 25, 48, 12), S.line(25, 48, 54, 14, 12)), '#c3f870', '#368132');
  result.cross = control(S.union(S.line(13, 13, 51, 51, 12), S.line(51, 13, 13, 51, 12)), '#ff7952', '#a51217');
  // the fleet: a ship under sail, an anchor, a ship behind a bar
  const ship = S.union(S.poly([[5, 40], [13, 45], [50, 45], [59, 31], [61, 42], [52, 57], [13, 57]]), S.line(32, 45, 32, 6, 3.6), S.poly([[13, 9], [50, 9], [54, 22], [49, 36], [14, 36], [18, 22]]));
  result.fleet = control(ship, '#f3dcae', '#a5602c');
  result.blockade = control(S.union(S.sub(ship, S.line(8, 8, 56, 58, 13)), S.line(10, 10, 54, 56, 7)), '#ff9468', '#a51217');
  result.anchor = control(S.union(S.ring(32, 11, 7, 5), S.line(32, 18, 32, 56, 7), S.line(19, 25, 45, 25, 6), S.arc(32, 33, 23, 7, 0.1 * Math.PI, 0.9 * Math.PI)), '#dce8ee', '#54788c');
  result.menu = control(S.union(...[15, 32, 49].map(y => S.rect(32, y, 25, 5, 3))), '#fff0bd', '#bd762a');
  return result;
};
