# Imperium — реализация по GDD 0.2 и Архитектуре 0.2

Античная стратегия: политическая карта, сезонный ход, автономный тактический бой.
Спецификация — [GDD 0.2](docs/Imperium_GDD_v0.2.md) и [Архитектура 0.2](docs/Imperium_Architecture_v0.2.md)
(копии исходных документов). Текущее состояние работ и принятые упрощения —
[IMPLEMENTATION_STATUS.md](docs/IMPLEMENTATION_STATUS.md).

## Что уже работает (этапы 1–5 по §15 архитектуры)

- **Ядро C++17** без внешних зависимостей: `sim_foundation`, `sim_math`, `sim_graph`,
  `sim_content`, `sim_persistence`, `sim_modifiers`, `sim_strategy`, `sim_tactics`.
- **TacticsCore** — детерминированный бой с шагом 50 мс: приказы держать/наступать/обходить/
  прикрывать/резерв, задержки, строи, реки и броды, контакт, потери по формулам §12 GDD
  (позиция, усталость, мораль, потери, бегство, влияние бегства союзника), залпы стрелков,
  одиночный вызов `write_frame`.
- **Контрольная постановка «Два брода»** (§18 GDD): фикстура `tools/battle_lab/fixtures/two_fords.json`,
  два плана — `west_advance` (A) и `east_reserve` (B). Проверено: на тике 612 центр конницы
  y = 120 080 мм, на 613 — 119 920 мм; прорыв линии и активация резерва (токен 4) — тик 613;
  первый контакт — 817; первое бегство — 1080 (конница, потери); римские пращники живы (80/80).
- **StrategyCore (прототип)** — двойная запись `Ledger` с системными счетами и запретом
  овердрафта; заявки на марш, встречные обмены по ребру, вход в одну область, приоритет
  инициативы и ID, третья враждебная сторона, заморозка области и армий до конца сезона,
  перенос контроля по исходу политики.
- **Слой игры `imperium_game`** — каталог отрядов, школ и наборов собирается из пакетов: `content/base/`
  (8 отрядов и 5 школ из §10 GDD) и включённых модов, после `extends` и патчей. Адаптер `battle_rules`
  (армия → `BattleSpec` с проверкой набора школы, `BattleResult` → потери).
- **Моды без пересборки (шаг 3 §15)** — пример `content/examples/campanian_guard` поверх настоящего базового
  набора даёт новый отряд, который сражается в бою; движок событий на данных (`scenario/events`): реестр условий
  и эффектов, проверка пакета при загрузке, атомарный выбор ветки через `Ledger`, кулдаун в сохранении,
  детерминированный выбор кандидата на начале сезона.
- **Фиксация профиля (§11)** — `content_id` (SHA-256 точных байтов пакета), `sim_fingerprint` (только игровые
  данные: переводы и визуальные поля его не меняют), `mods.lock`, архив `package_store/<content_id>/`, открытие
  кампании по lock-файлу без подмены пакетов, явный выбор автора конфликта профилем, переводы с резервным `en`.
- **Игровой срез (этап 5)** — `content/scenarios/italy_slice/italy_slice.json`:
  30 провинций (соседство по границам на карте Италии), 6 стран (Рим — игрок, Этрурия, Самний, Лукания, Тарент, Сеноны),
  12 армий, 3 стартовые войны, 60 сезонов, победа по славе и ранняя победа. В кампании: несколько
  войн и счёт по паре стран, бои до 12 отрядов на сторону (остальные вне поля), авторазрешение
  ИИ–ИИ внутри Resolving; посольства, торговля (2–8 золота/сезон, маршрут по своим/союзным землям,
  оплата в P5, блокада 2 сезона, расторжение войной, импорт лошадей), союзы (до 2, защитный
  призыв), претензии, объявление войны, очереди строительства (5 зданий, слоты 3/4, стены +2
  стойкости) и найма (казармы/лошади, весенняя скидка, новые армии `levy_N`), ИИ-развитие,
  слава с тай-брейком и **ранняя победа**: 4 из 6 региональных столиц 8 сезонов подряд
  (`early_victory`, приоритет над финальной славой). **P1-черновики и P2:** команды планирования
  и дипломатии проверяются на копии состояния с прежними черновиками и применяются (списание,
  очереди, договоры, войны, мир) в P2; `view()` показывает проекцию черновиков, отмена постройки/
  найма до P2 бесплатна, неприменимый в P2 черновик пропускается с `draft_cancelled`; ИИ-развитие
  также в P2. Снимок состояния v10 (читает v2–v9, хранит черновики, тактику боя, требования мира, державу, политику, законы, займы, цены, вассалов, коалиции и договоры). `Session::preview` в кампании
  проверяет черновики (включая отмену) на копии состояния без мутации. CLI: `--validate`,
  `--save/--load` между сезонами (8+8 = 16 подряд). Контрольные суммы seed 42: сезон 1
  `0x6909f576c099e41d`, сезон 9 `0x4f01bf27a7915c57`, 60 сезонов `0xa6d54eb403efbfce`; эталоны
  «Италии» `0x293141e04e9225cb` / `0x50959dd426b7304d` не изменились. Клиент Defold показывает
  срез и «Италию» на одном экране (сетка до 30 провинций, 6 стран, войны/дипломатия, очереди,
  действия `E/F/B/N/X/Y/M/T/A/W/K/I/S/C/R/L`, клик по провинции/стране), тексты кампании — из
  пакетных локалей EN/RU (`L`), шрифт с кириллицей `/fonts/ui.font`; смоук Edge сверяет
  контрольные суммы клиента и CLI для обоих сценариев (включая RU-режим). Упрощения и отличия от
  GDD — в [IMPLEMENTATION_STATUS.md](docs/IMPLEMENTATION_STATUS.md).
- **Инструменты**: `battle_lab` (самостоятельный клиент тактики), `strategy_lab`
  (самостоятельный клиент стратегии), `packc` (проверка пакетов), `simulator`
  (сезон/партии кампании: `--scenario italy|italy_slice --seed N --runs N --seasons N [--json]
  [--content dir] [--validate] [--save file] [--load file]`).
- **Малая кампания (этап 4)** — `games/imperium/campaign/`, сценарий `content/scenarios/italy/italy.json`:
  8 провинций, 2 страны (Рим и Самний), 4 армии, 3 крепости, 16 сезонов. Фазы сезона P0–P9:
  приказы/события/мир, эффекты событий на казну и столицу, марш через StrategyCore с отложенными
  столкновениями, осады и стойкость, налоги/рынок/фермы/администрация/содержание (пример бюджета §05
  совпадает: +10 золота за лето), гражданское потребление, пайки, сеть снабжения (3 ребра), обозы,
  голод (−5% и «голод» на T+1), распределение военных потерь по населению, рост/рекруты (пример §05:
  19 959 жителей, 19 рекрутов, остатки 0.7/0.959), пополнение до 10% штата, лояльность, усталость от
  войны, кризис казны, слава и условия победы, белый мир и уступка занятой провинции с перемирием 8 сезонов.
  Столкновения P3 играются через `Session` (Deployment → Fighting → Report → `accept_report`), потери,
  опыт и отход применяются ровно один раз; голод/кризис дают −15 стартовой морали. Снимок кампании
  восстанавливается в любой фазе (догон активного боя). События пакетов (`campanian_guard:veterans`)
  применяются к настоящей казне и лояльности столицы кампании (CLI/тесты).
- **Контракт `Session` (срез + кампания)** `games/imperium/session` — фазы Planning → Resolving →
  Deployment → Fighting → Report → Finished, ревизии, идемпотентность `request_id`, `preview`
  (в бою — расстановка с тика 0, в кампании — проверка черновиков на копии состояния без
  мутаций); для кампании — команды `set_order`, `choose_event`, `propose_peace`, `commit_orders`,
  `order_build`, `order_recruit`, `cancel_build`, `cancel_recruit`, `set_claim`, `declare_war`,
  `embassy`, `propose_trade`, `propose_alliance`, `auto_battle`/`commit_plan`, `accept_report`,
  пошаговый `advance(1)` по фазам P2–P9 и восстановление состояния `snapshot`/`restore_campaign`
  (campaign-секция v9, чтение v2–v8).
- **Нативное расширение `sim_ext`** (`clients/defold/sim_ext`) — Lua-модуль `sim` (`open`, `query`,
  `preview`, `submit`, `advance`, `write_frame`, `save`, `restore`, `close`); исходники ядра (17 TU)
  заносятся `tools/stage_defold/stage_defold.ps1`, тест `defold_stage_in_sync` падает, если копии
  ядра, `data/italy_slice.json` или `data/locales/{en,ru}.json` отстали. В `View.campaign` отдаются
  страны, провинции с очередями и армиями, `wars`, `relations`, `alliances`, `trades`, `claims`,
  `pending_orders`. Собирается облачным Build Server Defold в составе wasm-бандла.
- **Клиент Defold** `clients/defold/` — играбельный клиент с мышью: главное меню (продолжить,
  «Италия» 30 провинций, короткая кампания «Рим против Самния», бой «Два брода», язык EN/RU),
  экран кампании и экран боя. Карта кампании — Италия с реальной береговой линией, нарисована
  процедурно (`tools/art/gen_art.js`) на весь экран: глубины моря, горные хребты, леса, реки, дороги, цветные маски
  провинций по владельцу, границы держав толще провинциальных; у каждой державы своя геральдика, армии —
  знамёна с численностью. Карточка слева открывается по выбору: провинция (население, лояльность,
  оборона, постройки, очереди) или армия (полководец на монете, полки, опыт, снабжение), окна стройки и найма
  (недоступные варианты серые с причиной из `preview`), дипломатия (`lua/screens/diplomacy.lua`: слева
  список держав, в центре сведения о выбранной, справа действия с ценой или причиной отказа; война — со второго щелчка), событие, отчёт сезона
  (изменения ресурсов и хроника из журнала), окно боя игрока (командовать / автобой / автобой на
  весь сезон), итог кампании (слава, столицы, казна — в порядке подсчёта ядра). В бою кампании
  игрок выбирает тактику своих полков — «По уставу», «Общая атака», «Держать строй», «Обход
  конницей» (`commit_plan` с `stance`; хранится в снимке до `accept_report`, `auto_battle` её
  не берёт); камера центрируется на войсках. Экран боя: солдаты по отдельности (фронт гнётся, разрывы, пыль, павшие и бегущие),
  знамя отряда — герб, род войск, лычки опыта, полоска морали; поле боя зависит от местности провинции и времени
  года (равнина, лес, холмы, горы, побережье; зимой снег), планы A/B, скорость x1/x2/x4, отчёт. Автосохранение после каждого сезона
  (`sys.save`), «Продолжить» в меню. Тексты клиента — `data/locales/client_{en,ru}.json`, тексты
  контента — `data/locales/{en,ru}.json`; шрифты `ui`/`label`/`heading` (Source Sans Pro и PT Serif, OFL).
  Headless-смоук Edge (`tools/smoke/run_smoke.ps1`): 0 ошибок Lua/JS (включая RU-режим);
  контрольные суммы боя совпадают с `battle_lab`, «Италии» сезон 1 (`0x293141e04e9225cb`) и среза —
  сезон 1 (`0x6909f576c099e41d`) и все 60 сезонов (`0xa6d54eb403efbfce`) — совпадают с `simulator`;
  проверяются приказ найма через окно, бой кампании с тактикой «Держать строй» и продолжение из сохранения.
  Скриншоты — `docs/screenshots/` и `out/smoke/`.

## Сборка и тесты

Требования: CMake ≥ 3.24, Ninja (или Visual Studio), компилятор C++17.
Эталонная сборка выполнена Clang 23.1.8 (llvm-mingw, UCRT) + CMake 4.5.2 + Ninja 1.12.1;
CLI-утилиты линкуются со статическим рантаймом и запускаются без PATH тулчейна.

```powershell
# пример для тулчейна из ..\_tools
$tools = "..\_tools"
$env:PATH = "$tools\cmake\bin;$tools\ninja;$tools\llvm-mingw\bin;$env:PATH"
$env:CC  = "$tools\llvm-mingw\bin\clang.exe"
$env:CXX = "$tools\llvm-mingw\bin\clang++.exe"

cmake --preset dev
cmake --build --preset dev
ctest --preset dev --output-on-failure

# только библиотеки и лаборатории (без games/, content/, packc, simulator)
cmake --preset dev-no-imperium
cmake --build --preset dev-no-imperium
ctest --preset dev-no-imperium

# MSVC x64 (Visual Studio Build Tools 2022 + vcvars64 + Ninja), пресет dev-msvc
tools\build_msvc.cmd
```

### Команды

```powershell
out\dev\battle_lab.exe --case two_fords --plan east_reserve --seed 42
out\dev\battle_lab.exe --case two_fords --plan west_advance --seed 42
out\dev\battle_lab.exe --case two_fords --plan east_reserve --json   # итог в JSON
out\dev\battle_lab.exe --case two_fords --plan east_reserve --trace 200  # позиции (stderr)

out\dev\strategy_lab.exe --case swap --outcome attacker_wins   # defender_wins | draw
out\dev\packc.exe validate --packages content
out\dev\packc.exe resolve --packages tests\fixtures\packages --profile tests\profiles\guard.json
out\dev\packc.exe lock content\base content\examples\campanian_guard   # проверка, content_id, отпечаток, mods.lock

# кампания «Италия»: сезон 1 (checksum 0x293141e04e9225cb), полная кампания 16 сезонов, серия seed'ов
out\dev\simulator.exe --scenario italy --seed 42 --seasons 1
out\dev\simulator.exe --scenario italy --seed 42 --seasons 16 --json
out\dev\simulator.exe --scenario italy --seed 42 --runs 10 --seasons 1
out\dev\simulator.exe --scenario italy --seed 42 --seasons 1 --content content\base --content content\examples\campanian_guard

# игровой срез: 30 провинций, 6 стран, 60 сезонов (checksum 0xa6d54eb403efbfce), проверка и сохранения
out\dev\simulator.exe --scenario italy_slice --validate
out\dev\simulator.exe --scenario italy_slice --seed 42 --seasons 16
out\dev\simulator.exe --scenario italy_slice --seed 42 --seasons 8 --save out\slice.bin
out\dev\simulator.exe --load out\slice.bin --seasons 8
```

Пример мода: `content/examples/campanian_guard/` (отряд-наследник `base:spearmen`, патч римского ростера
`add_unique`, событие «Стража просит награду», локали RU/EN); профиль для проверки — `tests/profiles/guard.json`.

### Клиент Defold

```powershell
# 1) перенести исходники ядра в расширение и данные сценария в клиент
powershell -ExecutionPolicy Bypass -File tools\stage_defold\stage_defold.ps1
# 2) собрать wasm-бандл (нативное расширение компилируется Build Server Defold)
powershell -ExecutionPolicy Bypass -File clients\defold\build_web.ps1
#    бандл: out\defold-web\Imperium\index.html
# 3) headless-смоук полного сценария боя и сезона кампании (нужны node + Edge/Chrome)
powershell -ExecutionPolicy Bypass -File tools\smoke\run_smoke.ps1
#    скриншоты: out\smoke\*.png; сверяет checksum сезона кампании из клиента с out\dev\simulator.exe
```

### Клиент Defold: управление

- Левая кнопка: по армии — выбрать, по провинции — карточка. Правая кнопка по провинции — маршрут выбранной армии
  (путь ищется по соседям), Shift + правая — ещё одна точка маршрута; длинный путь армия проходит за несколько сезонов.
- Tab — следующая армия без приказа, Enter — завершить сезон или главная кнопка окна, Esc — закрыть окно или выйти в меню.
- У выбранной армии подсвечены достижимые провинции с ценой перехода, возможные сражения и граница снабжения
  (проверяет `preview` ядра); наведение на противника показывает оценку сил.
- Новая кампания из меню начинается с окна цели и случайного зерна; ход к цели виден над «Концом
  сезона». Сохранять и продолжать можно в любой фазе, в том числе посреди боя.
- Клавиши для отладки и смоука: `I`/`S` — «Италия»/срез, `C` — бой, `L` — язык,
  `E` — сценарный сезон (как в CLI), `F` — доиграть кампанию, `Enter` — конец сезона;
  в бою `1`/`2` — план, `Space`/`Enter` — дальше, `R` — заново.
- Смоук печатает `SMOKE:CAMPAIGN_CHECKSUM=...` (сезон 1) и `SMOKE:CAMPAIGN_FINAL_CHECKSUM=...`
  (доигрыш); `run_smoke.ps1` сравнивает их с `simulator --scenario italy|italy_slice --seed 42
  --seasons 1|16`.
- Соседство провинций большой кампании выводится из нарисованных границ:
  `node tools/art/gen_art.js --neighbors italy_slice` записывает его в сценарий (это меняет игру и
  контрольные суммы: после команды нужны `stage_defold.ps1` и тесты).
- Держава большой кампании — блок сценария `realm`: 15 цепочек построек с уровнями, товары, 15 реформ,
  верования, боги и обряды. Экран города — кнопка «Город» у провинции, налоги, реформы и религия — «Держава»
  вверху; справа внизу карты — режимы (правители, друзья и враги, лояльность, процветание, вера).
- Дипломатия большой кампании — блок `diplomacy`: страх соседей и коалиции, вассалы, договоры о ненападении, гарантии,
  подарки, мир за выкуп или подчинение; `vassals: [["сюзерен", "вассал"]]` задаёт вассалов со старта. У стилей ИИ —
  `pacts`, `vassals`, `guarantees`, `careful`. Без блока действуют только прежние правила. Код — `campaign_diplomacy.cpp`.
- Законы, займы и рынок большой кампании — `politics.laws` (варианты, кто за и против, эффекты; закон с `constitution` меняет строй),
  `politics.loans`, голоса строя `ruler_voice`/`people_voice`, стартовые законы `countries[].laws`, пожелания ИИ `ai_styles[].laws`;
  цены — `realm.goods[].price` (десятые золота на 10 000 жителей) и `war` (% за каждую войну), правила — `realm.market`.
  Цепочки событий: `next` и `after` у ответа, событие-продолжение с `weight: 0`. Код — `campaign_laws.cpp` и `run_market`.
- Политика большой кампании — блок `politics` и `houses` у стран: дома, люди и должности, привилегии,
  требования, великие цели, события. В клиенте — вкладки «Дома» и «Люди» в окне «Держава»; перед новой
  кампанией выбирается одна из шести стран (`StartSpec.player`). Тексты — `data/locales/politics_{en,ru}.json`.
- Стили правления ИИ — данные сценария (`ai_styles`, у страны `ai_style`): завоеватели (Самний),
  налётчики (сеноны), торговцы (Тарент), защитники (Этрурия), интриганы (Лукания). Слава за дела —
  `victory.glory`. Замер баланса на многих зёрнах: `node tools/balance/balance.js --seeds 32
  [--rome passive|conqueror|schemer|...]`.
- Арт: `node tools/art/gen_art.js` пересобирает `clients/defold/assets/*.png`, атласы и
  `data/maps/<сценарий>.json` (раскладка и маски провинций); вывод детерминирован, превью —
  `out/art_preview.png`.


## Структура

```text
engine/
  foundation/   Result, типы ID, fixed-point, SplitMix64 RNG, 128-бит помощники, тест-харнесс
  math/         дискретная таблица направлений (версия 1), геометрия прямоугольников (мм)
  graph/        Детерминированный Дейкстра, ограниченный BFS
  content/      JSON DOM/парсер, semver и диапазоны, манифесты и разрешение пакетов
  persistence/  Контейнер сохранений: заголовок, каталог секций, CRC32
  modifiers/    Реестр модификаторов и вычислитель (§9.1): add → pct → mul, группы, сроки
  strategy/     StrategyCore: Ledger, мир, заявки движения, встречи, политики
  tactics/      TacticsCore: BattleSpec/BattlePlan/Battle/BattleResult, кадры
games/imperium/ codecs (чтение пакетов с диска, каталог, локали), battle_rules, scenario (бой, события,
                загрузка содержимого игры), campaign (малая кампания и срез: загрузчик, P0–P9, бой, снимок v3), session, тесты
content/base/   manifest.json, definitions/{units,schools,rosters}/*.json (данные §10 GDD), locales/{en,ru}.json
content/scenarios/two_fords/  сценарный фикстур «Два брода»
content/scenarios/italy/      малая кампания «Италия» (8 провинций, 2 страны, 16 сезонов)
content/scenarios/italy_slice/ игровой срез (30 провинций, 6 стран, 60 сезонов, слава)
content/examples/campanian_guard/  пример мода (§9): манифест, отряд, патч ростера, событие, локали
tests/          фикстуры пакетов (tests/fixtures/packages), профили (tests/profiles), агрегатор sim_tests,
                проверка копий ядра в sim_ext (cmake/check_defold_stage.cmake)
tools/          battle_lab (+ fixtures/two_fords.json), strategy_lab, packc, simulator (кампания: сезон/партии),
                stage_defold/, smoke/ (web_smoke.js, run_smoke.ps1), art/ (gen_art.js, png.js)
clients/defold/ Клиент Defold: main/ (hud.gui + hud.gui_script — приложение), lua/screens/ (menu, campaign, battle),
                lua/ui/ (theme, kit, fmt), lua/ (gateway, store, l10n, chronicle), assets/ (арт и атласы),
                fonts/ (Source Sans Pro + OFL), sim_ext/ (нативное расширение), data/ (сценарии, maps/, locales/)
docs/           GDD 0.2, Архитектура 0.2, IMPLEMENTATION_STATUS.md, screenshots/
```
