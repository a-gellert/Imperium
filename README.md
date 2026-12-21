# Imperium — реализация по GDD 0.2 и Архитектуре 0.2

Античная стратегия: политическая карта, сезонный ход, автономный тактический бой.
Спецификация — [GDD 0.2](docs/Imperium_GDD_v0.2.md) и [Архитектура 0.2](docs/Imperium_Architecture_v0.2.md)
(копии исходных документов). Текущее состояние работ и принятые упрощения —
[IMPLEMENTATION_STATUS.md](docs/IMPLEMENTATION_STATUS.md).

## Что уже работает (этапы 1–5 по §15 архитектуры; этап 5 — ядро и CLI, UI отстаёт)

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
- **Игровой срез (этап 5, ядро и CLI)** — `content/scenarios/italy_slice/italy_slice.json`:
  30 провинций (сетка 6×5), 6 стран (Рим — игрок, Этрурия, Самний, Лукания, Тарент, Сеноны),
  12 армий, 3 стартовые войны, 16 сезонов, победа по славе. В кампании: несколько войн и счёт по
  паре стран, бои до 12 отрядов на сторону (остальные вне поля), авторазбой ИИ–ИИ внутри Resolving;
  посольства (+15/8 сезонов, откат 4), торговля (2–8 золота/сезон на 8 сезонов, маршрут по своим/
  союзным землям, оплата в P5, блокада 2 сезона, расторжение войной, импорт лошадей), союзы (до 2,
  защитный призыв), претензии (8 влияния, T+2..T+9, скидка уступки 20), объявление войны (без
  претензии −5 лояльности своих городов), очереди строительства (5 зданий, слоты 3/4, стены +2
  стойкости) и найма (казармы/лошади, весенняя скидка, 1–2 сезона, новые армии `levy_N`), ИИ
  (марш к ближайшим владениям врага, стройка/набор при `ai_develop`), слава и победитель по
  тай-брейку. Снимок состояния v2; CLI: `--validate`, `--save/--load` между сезонами
  (8+8 сезонов = 16 подряд: checksum `0x2807d68505b5d91a`), переводы 49 ключей en/ru.
  Упрощения и отличия от GDD — в [IMPLEMENTATION_STATUS.md](docs/IMPLEMENTATION_STATUS.md).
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
  Deployment → Fighting → Report → Finished, ревизии, идемпотентность `request_id`, `preview`-расстановка
  с тика 0; для кампании — команды `set_order`, `choose_event`, `propose_peace`, `commit_orders`,
  `auto_battle`/`commit_plan`, `accept_report`, пошаговый `advance(1)` по фазам P2–P9 и восстановление
  состояния `snapshot`/`restore_campaign`.
- **Нативное расширение `sim_ext`** (`clients/defold/sim_ext`) — Lua-модуль `sim` (`open`, `query`,
  `preview`, `submit`, `advance`, `write_frame`, `save`, `restore`, `close`); исходники ядра заносятся
  `tools/stage_defold/stage_defold.ps1`, тест `defold_stage_in_sync` падает, если копии отстали от ядра.
  Собирается облачным Build Server Defold в составе wasm-бандла.
- **Клиент Defold** `clients/defold/` — вьюер «Двух бродов» и экран кампании: поле/карта 8 провинций,
  прямоугольники строёв, подписи, кнопки Commit / Start / Skip / Speed ×1 ×2 ×4 / Accept / New battle и
  сценарный сезон кампании (`C` — переключение режимов, `E`/Enter — сезон, `R` — новая кампания, клик по
  провинции — карточка). Headless-смоук Edge (`tools/smoke/run_smoke.ps1`): 0 ошибок Lua/JS, контрольные
  суммы боя совпадают с `battle_lab`, а сезон кампании (`0x293141e04e9225cb`) совпадает с `simulator`.
  Скриншоты — `docs/screenshots/`.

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

# игровой срез: 30 провинций, 6 стран, 16 сезонов (checksum 0x2807d68505b5d91a), проверка и сохранения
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

### Клиент Defold: кампания

- `C` — переключить боевой вьюер «Два брода» и экран кампании «Италия» (ресурс `/data/italy.json`).
- `E` / `Enter` — выполнить сценарный сезон (армия 1 идёт на Беневент → столкновение → авто-бой →
  отчёт → сезон 2); `R` — новая кампания; клик по провинции — подробности в панели.
- Смоук печатает `SMOKE:CAMPAIGN_CHECKSUM=0x...`; `run_smoke.ps1` сравнивает его с выводом
  `out\dev\simulator.exe --scenario italy --seed 42 --seasons 1` (ожидается `0x293141e04e9225cb`).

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
                загрузка содержимого игры), campaign (малая кампания: загрузчик, P0–P9, бой, снимок), session, тесты
content/base/   manifest.json, definitions/{units,schools,rosters}/*.json (данные §10 GDD), locales/{en,ru}.json
content/scenarios/two_fords/  сценарный фикстур «Два брода»
content/scenarios/italy/      малая кампания «Италия» (8 провинций, 2 страны, 16 сезонов)
content/scenarios/italy_slice/ игровой срез (30 провинций, 6 стран, 16 сезонов, слава)
content/examples/campanian_guard/  пример мода (§9): манифест, отряд, патч ростера, событие, локали
tests/          фикстуры пакетов (tests/fixtures/packages), профили (tests/profiles), агрегатор sim_tests,
                проверка копий ядра в sim_ext (cmake/check_defold_stage.cmake)
tools/          battle_lab (+ fixtures/two_fords.json), strategy_lab, packc, simulator (кампания: сезон/партии),
                stage_defold/, smoke/ (web_smoke.js, run_smoke.ps1)
clients/defold/ Клиент Defold: main/ (вьюер боя), input/, lua/ (gateway, store, presenters),
                sim_ext/ (нативное расширение), data/ (сценарий как custom resource)
docs/           GDD 0.2, Архитектура 0.2, IMPLEMENTATION_STATUS.md, screenshots/
```
