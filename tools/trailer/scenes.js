// What tools/trailer/capture.js plays and films. Coordinates of a 1280x720 screen; the field of a battle is x 8-888, y 60-645.
'use strict';
const START = 'until:SMOKE:READY,60;wait:0.8;key:S;wait:1', END = 'click:1135,677';
const { provinces } = require('../../clients/defold/data/maps/italy_slice.json'), c = provinces.find((p) => p.key === 'capua').center;
const CAPUA = `${Math.trunc(c[0])},${Math.trunc(56 + c[1])}`;
module.exports = {
  realm: { seed: 42, steps: [START, 'click:864,28;wait:0.7;click:558,76;wait:0.5;click:196,300;wait:0.5;still:reforms;clip:reforms,0.95,60,34,1160,110,62,1060;click:974,76;wait:0.6;still:houses;clip:houses,0.95,60,34,1160,110,62,1060;key:Escape;wait:0.4',
    'click:1001,28;wait:0.7;still:diplomacy;clip:diplomacy,0.95,60,34,1160,110,62,1060;key:Escape;wait:0.4;still:italy;clip:italy,2.7,150,66,960,330,130,680'] },
  world: { seed: 42, steps: ['until:SMOKE:READY,60;wait:0.6;click:306,314;wait:0.8;key:ArrowRight;wait:0.9;still:world;clip:world,2.7,24,138,604,120,150,430'] },
  battle: { seed: 55, steps: [START, END, 'wait:2.5;key:Enter;wait:1.8;click:1090,677;wait:0.5;click:1084,403;wait:0.2;click:1124,620;wait:0.1',
    'clip:march,2.7,8,62,880,60,100,800;skip:12.5;click:1062,620;wheel:600,500,-120;wait:1.2;wheel:600,500,-120;wait:1.2;wheel:600,500,-120;wait:1.2;wheel:600,500,-120;wait:1.2;move:640,700;skip:0.6;clip:clash,2.7,300,290,620,350,310,550;click:1124,620;skip:1.6;click:1062,620;clip:melee,2.7,330,310,580,370,330,500;skip:0.5;still:battle;click:1124,620;skip:2;click:1062,620;clip:rout,1.5,300,290,620,340,310,560'] },
  storm: { seed: 17, steps: [START, 'key:Tab;wait:0.4;rclick:824,322;wait:0.4;key:Enter;wait:0.3', END, 'wait:3.2;key:Escape;wait:0.4;key:Tab;wait:0.4;click:174,346;wait:0.3', END,
    'until:SMOKE:BATTLE_PROMPT,10;wait:0.4;key:Enter;wait:1.3;click:1090,677;wait:0.5;click:1124,620;skip:3;clip:ram,2.7,8,62,880,160,90,640;skipto:SMOKE:SIEGE wall_open,40;clip:gate,2.7,180,70,600,250,90,440;still:gate'] },
  sally: { seed: 78, steps: [START, END, 'until:SMOKE:BATTLE_PROMPT,10;wait:0.4;click:636,526;wait:4;key:Escape;wait:0.5', `click:${CAPUA};wait:0.5;click:173,451;wait:0.5`, END, 'wait:0.8;click:634,552;wait:0.8', END,
    'until:SMOKE:BATTLE_PROMPT season=2,10;wait:0.5;key:Enter;wait:1.4;click:1090,677;wait:0.8;click:1124,620;clip:night,1.4,8,62,880,100,80,720;skipto:SMOKE:SIEGE fire,40;clip:fire,2.7,180,62,620,270,64,440;still:siege'] },
};
