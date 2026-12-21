# Imperium — реализация по GDD 0.2 и Архитектуре 0.2

Античная стратегия: политическая карта, сезонный ход, автономный тактический бой.
Спецификация — [GDD 0.2](docs/Imperium_GDD_v0.2.md) и [Архитектура 0.2](docs/Imperium_Architecture_v0.2.md)
(копии исходных документов). Текущее состояние работ и принятые упрощения —
[IMPLEMENTATION_STATUS.md](docs/IMPLEMENTATION_STATUS.md).

## Что уже работает (этап 1–2 по §15 архитектуры)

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
- **Инструменты**: `battle_lab` (самостоятельный клиент тактики), `strategy_lab`
  (самостоятельный клиент стратегии), `packc` (проверка пакетов).
- **Контракт `Session` (срез)** `games/imperium/session` — фазы Planning → Resolving → Deployment →
  Fighting → Report → Finished, ревизии, идемпотентность `request_id`, `preview`-расстановка с тика 0.
- **Нативное расширение `sim_ext`** (`clients/defold/sim_ext`) — Lua-модуль `sim` (`open`, `query`,
  `preview`, `submit`, `advance`, `write_frame`, `save`, `restore`, `close`); исходники ядра заносятся
  `tools/stage_defold/stage_defold.ps1`, тест `defold_stage_in_sync` падает, если копии отстали от ядра.
  Собирается облачным Build Server Defold в составе wasm-бандла.
- **Клиент Defold** `clients/defold/` — рабочий вьюер «Двух бродов»: поле, реки и броды, прямоугольники
  строёв с поворотом, подписи (токен, численность, мораль), выбор плана A/B, Commit / Start / Skip /
  Speed ×1 ×2 ×4 / Accept / New battle, клавиши 1/2/Enter/Space/R. Проверен headless-смоуком (0 ошибок
  Lua/JS, контрольные суммы совпадают с `battle_lab`); скриншоты — `docs/screenshots/`.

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
# 3) headless-смоук полного сценария боя (нужны node + Edge/Chrome)
powershell -ExecutionPolicy Bypass -File tools\smoke\run_smoke.ps1
#    скриншоты: out\smoke\*.png
```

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
games/imperium/ codecs (чтение пакетов с диска, каталог), battle_rules, scenario (бой, события,
                загрузка содержимого игры), session, тесты
content/base/   manifest.json, definitions/{units,schools,rosters}/*.json (данные §10 GDD), locales/{en,ru}.json
content/scenarios/two_fords/  сценарий «Два брода» для сессии и клиента
content/examples/campanian_guard/  пример мода (§9): манифест, отряд, патч ростера, событие, локали
tests/          фикстуры пакетов (tests/fixtures/packages), профили (tests/profiles), агрегатор sim_tests,
                проверка копий ядра в sim_ext (cmake/check_defold_stage.cmake)
tools/          battle_lab (+ fixtures/two_fords.json), strategy_lab, packc, simulator (заглушка),
                stage_defold/, smoke/ (web_smoke.js, run_smoke.ps1)
clients/defold/ Клиент Defold: main/ (вьюер боя), input/, lua/ (gateway, store, presenters),
                sim_ext/ (нативное расширение), data/ (сценарий как custom resource)
docs/           GDD 0.2, Архитектура 0.2, IMPLEMENTATION_STATUS.md, screenshots/
```
