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
- **Слой игры `imperium_game`** — каталог базового набора (8 отрядов и 5 школ из §10 GDD,
  `content/base/`), адаптер `battle_rules` (армия → `BattleSpec`, `BattleResult` → потери).
- **Инструменты**: `battle_lab` (самостоятельный клиент тактики), `strategy_lab`
  (самостоятельный клиент стратегии), `packc` (проверка пакетов).
- **Клиент Defold** `clients/defold/` — каркас проекта (тонкий GUI-экран статуса, `lua/gateway.lua`,
  `lua/store.lua`, `lua/presenters/status.lua`). Сборка веб-бандла проверена Bob 1.14
  (3,6 МБ). Нативное расширение `sim_ext` и контракт `Session` ещё не подключены (см. статус).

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
```

### Команды

```powershell
out\dev\battle_lab.exe --case two_fords --plan east_reserve --seed 42
out\dev\battle_lab.exe --case two_fords --plan west_advance --seed 42
out\dev\battle_lab.exe --case two_fords --plan east_reserve --json   # итог в JSON
out\dev\battle_lab.exe --case two_fords --plan east_reserve --trace 200  # позиции (stderr)

out\dev\strategy_lab.exe --case swap --outcome attacker_wins   # defender_wins | draw
out\dev\packc.exe validate --packages content
```

### Клиент Defold

```powershell
powershell -ExecutionPolicy Bypass -File clients\defold\build_web.ps1
# бандл: out\defold-web\Imperium\index.html (открыть через локальный HTTP-сервер)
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
games/imperium/ Каталог базового набора (codecs), адаптер battle_rules, тесты
content/base/   manifest.json, units.json, schools.json (данные §10 GDD)
tools/          battle_lab (+ fixtures/two_fords.json), strategy_lab, packc, simulator (заглушка)
clients/defold/ Каркас клиента Defold и Lua-слой (gateway, store, presenters)
tests/          Агрегатор sim_tests (цель зависит от всех зарегистрированных тестов)
docs/           GDD 0.2, Архитектура 0.2, IMPLEMENTATION_STATUS.md
```
