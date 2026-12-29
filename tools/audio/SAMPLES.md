# Записанные звуки боя и их источники

Боевые звуки в `clients/defold/assets/sounds/` собраны из записей с [Freesound](https://freesound.org/) под лицензией
**CC0 1.0** (общественное достояние: можно копировать, изменять и использовать в коммерческих целях без разрешения;
указание автора не обязательно, но авторы перечислены ниже). Интерфейс (`click`, `order`, `pick`, `refuse`) по-прежнему
синтезируется `gen_audio.js`.

`build_samples.js` скачивает HQ-превью MP3 (не оригинальные WAV/FLAC), режет и микширует их по рецептам из скрипта и
кодирует в OGG Vorbis 22,05 кГц моно. Повторная сборка:

```powershell
node tools/audio/build_samples.js   # нужен ffmpeg в PATH (или переменная FFMPEG=путь к ffmpeg)
node tools/audio/gen_audio.js       # синтезирует интерфейс и пишет main/sounds.go; записанные .ogg не трогает
```

## Что откуда взято

| Звук в игре | Запись на Freesound | Автор | Ссылка |
|---|---|---|---|
| `clash1`, `clash3` | Swords Clashing | Sam300Productions | https://freesound.org/people/Sam300Productions/sounds/611765/ |
| `clash2` | Swords Clash - High Quality #2 | Christopherderp | https://freesound.org/people/Christopherderp/sounds/364530/ |
| `impact` | heavy sword against sword or shield | marchelonia | https://freesound.org/people/marchelonia/sounds/588278/ |
| `impact` | SHIELDHIT1.wav | fonografico | https://freesound.org/people/fonografico/sounds/636103/ |
| `impact` | Punch 2 - Heavy.ogg | steveuk87 | https://freesound.org/people/steveuk87/sounds/490769/ |
| `impact` | Heavy Slam Impact | Qvantor | https://freesound.org/people/Qvantor/sounds/879268/ |
| `impact`, `ram` | S24-21 Battering ram an large heavy door.wav | craigsmith | https://freesound.org/people/craigsmith/sounds/675827/ |
| `melee` | Vikings in battle (swords crossing, shields bashing, men yelling) | DeadVDI | https://freesound.org/people/DeadVDI/sounds/376646/ |
| `cry_charge` | CRWDBatl_Crowd Yells Charge, Continues (Shane Vincent, GSC 2024) | ShangusBurger | https://freesound.org/people/ShangusBurger/sounds/764049/ |
| `cry_rout` | Crowd in panic | IENBA | https://freesound.org/people/IENBA/sounds/491405/ |
| `horn_attack` | war horn.wav | adharca | https://freesound.org/people/adharca/sounds/539956/ |
| `horn_rout` | Battle_horn_1.wav | kirmm | https://freesound.org/people/kirmm/sounds/392180/ |
| `volley` | volley of arrows01.wav | mcaseydesign | https://freesound.org/people/mcaseydesign/sounds/474121/ |
| `arrows_hit` | Arrow Impact | Twisted_Euphoria | https://freesound.org/people/Twisted_Euphoria/sounds/205938/ |
| `arrows_hit` | Arrow_Hit_1 | Mythmazter | https://freesound.org/people/Mythmazter/sounds/708223/ |
| `arrows_hit` | Arrow strike.mp3 | plantmonkey | https://freesound.org/people/plantmonkey/sounds/410751/ |
| `arrows_hit` | ARROW_WOOD_IMPACT_SINGLE_ARCHERY_01 | JoeDinesSound | https://freesound.org/people/JoeDinesSound/sounds/534956/ |
| `arrows_hit` | Arrow Impact | omerbhatti34 | https://freesound.org/people/omerbhatti34/sounds/521552/ |
| `crash` | S30-08 Wall falls down from fire damage.wav | craigsmith | https://freesound.org/people/craigsmith/sounds/675899/ |
| `blaze` | Fire Burning Loop | midimagician | https://freesound.org/people/midimagician/sounds/249418/ |
| `blaze` | fire crackling loop.wav | soundofsong | https://freesound.org/people/soundofsong/sounds/650574/ |
| `wind` | wind open field | Globofonia | https://freesound.org/people/Globofonia/sounds/553733/ |
| `march` | S24-27 Marching slowly with cityscape reverb; loop.wav | craigsmith | https://freesound.org/people/craigsmith/sounds/675075/ |
| `hooves` | Maxheadroom's Galloping Horse (39 sec. loop) | Podsburgh | https://freesound.org/people/Podsburgh/sounds/274898/ |
| `victory` | French horn and Timpani Fanfare short | marlocarlo | https://freesound.org/people/marlocarlo/sounds/803823/ |
| `defeat` | Viking Horn in D.wav | roemergruft | https://freesound.org/people/roemergruft/sounds/704440/ |

Лицензия всех перечисленных записей на момент скачивания (декабрь 2026): CC0 1.0,
https://creativecommons.org/publicdomain/zero/1.0/ — на страницах Freesound указано «Creative Commons 0».
Точные отрезки, склейки, петли и уровни — в `RECIPES` в `build_samples.js`.
