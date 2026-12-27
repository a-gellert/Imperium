# Imperium — материалы для Google Play

Черновик карточки приложения, технических настроек и деклараций Play Console.
Перед публикацией замените все плейсхолдеры (`example.com`, e-mail, имя разработчика) на реальные данные.

## 1. Карточка приложения

| Поле | Значение |
|---|---|
| Название (RU) | **Империум: державы древности** |
| Название (EN) | **Imperium: Ancient Strategy** |
| Package name (application ID) | `com.agellert.imperium` (рекомендуемый вариант, см. §5) |
| Версия | `0.2.0` (versionCode `1` для первого релиза) |
| Платформа | Android (AAB), Defold 1.14+ |
| Категория | Strategy |
| Теги (предложение) | Turn-based strategy, Historical, Empire, Single-player, 4X |
| Языки | русский, английский |
| Ориентация | альбомная и портретная (`dynamic_orientation = 1`) |
| Возрастной рейтинг | ориентировочно PEGI 7 / ESRB E10+ (подтвердить анкетой IARC) |
| Монетизация | без рекламы и встроенных покупок |
| Интернет | не требуется для игры (офлайн, локальные сохранения) |
| Разработчик | `<название разработчика / ИП / ФИО>` |
| E-mail поддержки | `support@example.com` |
| Сайт | `https://example.com/imperium` |
| Политика конфиденциальности | `https://example.com/imperium/privacy` |

## 2. Варианты названия (лимит Google Play — 30 символов)

| Вариант | Символов | Комментарий |
|---|---:|---|
| Империум: державы древности | 27 | основной RU-вариант |
| Империум: стратегия античности | 30 | альтернатива, ровно лимит |
| Империум: походы и слава | 24 | альтернатива |
| Imperium: Ancient Strategy | 26 | основной EN-вариант |
| Imperium: Rise of Powers | 24 | альтернатива |
| Imperium: Legions & Glory | 25 | альтернатива |
| Imperium: Ancient Empires | 25 | альтернатива |

## 3. Тексты карточки — русский

### Краткое описание (лимит 80 символов)

```text
Пошаговая стратегия античности: кампании, осады, тактические бои и дипломатия.
```

78 символов.

### Полное описание (лимит 4000 символов)

```text
Империум — пошаговая стратегия о державах древности. Возглавьте одну из цивилизаций античного мира, ведите армии в походы, берите города, плетите союзы и приведите свой народ к славе.

ЧЕТЫРЕ ЭПОХИ И ОТДЕЛЬНЫЕ СРАЖЕНИЯ
• «Античный мир» — 278 год до н. э.: 19 великих держав, 150 провинций и 42 малых государства от Британии до Ирана. 120 ходов.
• «Эллада» — IV век до н. э.: семь держав и 35 провинций от Пеллы до Наксоса. 60 ходов.
• «Италия» — Рим ещё не хозяин полуострова: шесть держав и 30 провинций. 60 ходов.
• «Рим против Самния» — короткая кампания на один вечер.
• «Два брода» — отдельная тактическая битва и обучение для новых полководцев.
Новичков проведёт советник: поход, осада, стройка, набор войск, реформы и переговоры.

УПРАВЛЯЙТЕ ДЕРЖАВОЙ
• Стройте города, казармы, порты, храмы и укрепления; развивайте ремёсла, торговлю и флот.
• Следите за казной, зерном, населением, лояльностью провинций и снабжением армий.
• Проводите реформы: всего 32 реформы в 16 парах, из пары можно выбрать только одну.
• Принимайте законы, меняйте строй, берите займы у знатных домов, назначайте полководцев и правителя.
• Ведите переговоры: посольства, торговля, союзы, династические браки, претензии, дань, вассалы и коалиции. Соседи помнят страх и предательства.

ВОЙНА И ТАКТИКА
• 51 род войск: пехота, конница, лучники, пращники, слоны, колесницы, боевые собаки, инженеры и наёмники из-за моря.
• Полководцы с чертами характера, опытом и авторитетом; правитель может сам встать во главе армии.
• Перед боем расставьте полки, выберите ширину строя и приказы: наступать, атаковать, держать строй, прикрывать, ждать в резерве, обходить с фланга.
• В бою приказы отрядам можно менять на ходу; местность, реки, броды, усталость, мораль и охват решают исход. Можно доверить бой полководцу.
• После сражения — подробная статистика: потери, причины бегства, переломные моменты.

ОСОБЕННОСТИ
• Детерминированная пошаговая кампания: игру можно сохранить и продолжить.
• Автосохранение и несколько слотов сохранений.
• Русский и английский языки.
• Играйте офлайн: без рекламы и покупок.
• Поддержка телефонов и планшетов, альбомной и портретной ориентации.
```

### Что нового (лимит 500 символов)

```text
Первый релиз. Кампании «Античный мир», «Эллада», «Италия», «Рим против Самния», тактическая битва «Два брода» и обучение. Тактические бои на спрайтах, флот, законы и реформы, дипломатия, сохранения и игра офлайн.
```

### Ключевые слова для описания

античная стратегия, пошаговая стратегия, Рим, Греция, тактика, кампания, империя, история, варгейм, офлайн игра, без рекламы.

## 4. Тексты карточки — English

### Short description (limit 80 characters)

```text
Turn-based ancient strategy: campaigns, sieges, tactical battles and diplomacy.
```

79 characters.

### Full description (limit 4000 characters)

```text
Imperium is a turn-based strategy game about the great powers of the ancient world. Lead one civilisation from a single city to an empire, march your armies, besiege cities, forge alliances and win glory for your people.

FOUR CAMPAIGNS AND STANDALONE BATTLES
• The Ancient World — 278 BC: 19 great powers, 150 provinces and 42 smaller states from Britain to Iran. 120 turns.
• Hellas — 4th century BC: seven powers and 35 provinces from Pella to Naxos. 60 turns.
• Italy — Rome does not yet rule the peninsula: six powers and 30 provinces. 60 turns.
• Rome against Samnium — a short campaign for one evening.
• Two Fords — a standalone tactical battle and a training ground for new commanders.
An adviser guides new players through marching, sieges, building, recruiting, reforms and diplomacy.

RULE YOUR REALM
• Build cities, barracks, ports, temples and fortifications; develop crafts, trade and fleets.
• Balance treasury, grain, population, provincial loyalty and army supplies.
• 32 reforms in 16 pairs: adopt one, lose the other.
• Pass laws, change your constitution, borrow from noble houses, appoint generals and a ruler.
• Negotiate with neighbours: embassies, trade, alliances, marriages, claims, tribute, vassals and coalitions.

WAR AND TACTICS
• 51 unit types: infantry, cavalry, archers, slingers, elephants, chariots, war dogs, engineers and overseas mercenaries.
• Commanders with traits, experience and authority; your ruler can take personal command of an army.
• Before battle, deploy your regiments, choose formation width and orders.
• Change orders during the fight: terrain, rivers, fords, fatigue, morale and flanking decide the outcome. Or let the commander handle the battle.
• Detailed after-battle statistics: casualties, causes of rout and turning points.

FEATURES
• Deterministic turn-based campaign with save and continue.
• Autosave and multiple save slots.
• English and Russian.
• Play offline — no ads, no in-app purchases.
• Phones and tablets, landscape and portrait orientation.
```

### What's new (limit 500 characters)

```text
First release. Campaigns: The Ancient World, Hellas, Italy, Rome against Samnium; the Two Fords tactical battle and a tutorial. Sprite-based battles, fleets, laws and reforms, diplomacy, saves and offline play.
```

## 5. Package name и сборка Android

### Package name (application ID)

Рекомендуемый вариант: **`com.agellert.imperium`** — привязан к GitHub-аккаунту владельца репозитория (`a-gellert`).
Альтернативы, если нужен другой неймспейс:

- `com.imperium.ancientstrategy`
- `com.imperium.ancientworld`
- `com.imperium.game`

Важно: package name задаётся один раз и **не меняется после первой публикации** в Google Play. Проверьте, что выбранный ID свободен и остаётся у вас навсегда. Домен не обязан существовать, но обратный домен `com.<владелец>.<игра>` — стандартная практика.

Сейчас в `clients/defold/game.project` нет секции `[android]`, поэтому Defold подставит `com.example.todo`. Перед сборкой добавьте:

```ini
[project]
version = 0.2.0

[android]
package = com.agellert.imperium
version_code = 1
```

Также проверьте в настройках Android-сборки Defold:

- target SDK — актуальный требуемый Google Play уровень (для новых приложений в 2026 году — Android 16 / API 36; сверьтесь с требованиями Play Console на дату релиза);
- minimum SDK — рекомендуется 24+ (или значение по умолчанию Defold, если не нужны старые устройства);
- архитектуры: `arm64-v8a` обязательно, `armeabi-v7a` по желанию;
- формат загрузки: **Android App Bundle (AAB)**, не APK;
- подпись: Play App Signing (ключ загрузки хранить в защищённом месте);
- версия `version_code` увеличивается перед каждой загрузкой в Play Console;
- иконка и adaptive icon для Android (сейчас в репозитории готовой store-иконки 512×512 нет).

## 6. Графика для карточки Google Play

| Ассет | Требование | Что подготовить |
|---|---|---|
| Иконка приложения | 512×512 px, PNG 32-bit, до 1 МБ, без прозрачности | Щит/орёл/лавровый венок на тёмном фоне; можно взять мотив `assets/ui/emblem_rome.png` и фирменных цветов `#140d08` / `#d8a654` |
| Feature graphic | 1024×500 px, PNG/JPEG, до 15 МБ | Название, карта Италии/Средиземноморья, силуэты легионеров или сцена битвы |
| Скриншоты телефона | 2–8 шт., PNG/JPEG, от 320 до 3840 px по стороне, 16:9 или 9:16 | Текущий английский набор: 5 кадров 1920×1080 в `google_play_2026_12/screenshots/`. Папка `google_play_screenshots/` — прошлый набор, цифры в нём устарели |
| Скриншоты 7″ tablet | 2–8 шт. | По возможности те же экраны в 16:10 / 4:3 |
| Скриншоты 10″ tablet | 2–8 шт. | По возможности те же экраны |
| Промо-видео | необязательно | `google_play_2026_12/trailer_en.mp4` (30 с, 1920×1080). Его нужно загрузить на YouTube: Google Play принимает только ссылку |

Что уже есть в репозитории:

- `google_play_2026_12/screenshots/` — текущий английский набор из 5 скриншотов 1920×1080: мир, битва, штурм стен, реформы, знатные дома. Собирается командой `node tools/screenshots/render_store.js` из чистых кадров `out/trailer/stills/`.
- `google_play_2026_12/trailer_en.mp4` — трейлер, 30 с, 1920×1080. Загрузите его на YouTube и укажите ссылку в Play Console.
- `google_play_screenshots/{en,ru}/` — прошлый набор из 8 скриншотов на язык. Цифры в нём устарели. Запасные кадры лежат в `google_play_screenshots/alternates/{en,ru}/`.
- Скриншоты собираются заново из чистых кадров игры: `node tools/screenshots/capture_raw.js --lang=all --jobs=2` (снимает `out/store_raw/<lang>/*.png` из `out/defold-web/Imperium` через `tools/smoke/web_smoke.js`) и `node tools/screenshots/render_aso.js --lang=all` (верстает подписи, рамку, медаль и бейдж; `--out=...` задаёт другую папку). Тексты и состав кадра правятся в `SLIDES` в `tools/screenshots/render_aso.js`.
- `out/smoke/*_1280x720.png` — рабочие скриншоты смоук-тестов (меню, кампания, бой, дипломатия, отчёты). Их можно использовать как черновики, но для магазина лучше брать готовые кадры выше.
- `docs/screenshots/imperium_icons.png` — лист игровых иконок, не является иконкой приложения 512×512.
- `tools/art/` и `clients/defold/assets/` — исходники графики для подготовки иконки и feature graphic.

## 7. Декларации Play Console

### App content

- **Ads**: нет рекламы.
- **In-app purchases**: нет.
- **App access**: полный доступ без логина, аккаунта и специальных инструкций.
- **Content rating (IARC)**: исторические сражения в стилизованной графике, без крови и расчленения; азартные игры, алкоголь, табак, шокирующий контент — нет. Ожидаемый рейтинг: PEGI 7 / ESRB E10+; итог определяется анкетой.
- **Target audience**: 13+ (или 12+); игра не ориентирована на детей младшего возраста. Если Play Console спросит про `Families`, выбирайте «нет».
- **Data safety**: приложение не собирает и не передаёт персональные данные; нет аналитики, рекламных SDK и сетевых запросов; сохранения и настройки хранятся локально на устройстве. Перед заполнением проверьте итоговый Android-манифест и список разрешений собранного AAB.
- **News / government / health / financial**: нет.
- **User-generated content**: обмен контентом между игроками отсутствует; локальные моды/пакеты не публикуются в интернете.

### Обязательные ссылки и контакты

- E-mail поддержки: `support@example.com`.
- Политика конфиденциальности: `https://example.com/imperium/privacy` (обязательна для карточки; черновик — в §8).
- Сайт/сообщество: `https://example.com/imperium` или страница GitHub репозитория.

## 8. Черновик политики конфиденциальности

> Это шаблон, а не юридическая консультация. Замените контакты, проверьте соответствие выбранному юрисдикции/стране и опубликуйте по постоянному URL до подачи приложения.

**RU**

Игра «Империум» не собирает, не хранит на серверах и не передаёт третьим лицам персональные данные пользователей. Игра работает офлайн; для игрового процесса не требуется учётная запись. Сохранения, настройки языка и другие игровые данные хранятся только локально на устройстве пользователя. Приложение не содержит рекламных и аналитических SDK. Вопросы по обработке данных: `support@example.com`.

**EN**

The game Imperium does not collect, store on servers or share personal data with third parties. The game works offline and does not require an account. Saves, language settings and other game data are stored locally on the user's device only. The app contains no advertising or analytics SDKs. Data enquiries: `support@example.com`.

## 9. Чек-лист перед публикацией

- [ ] Заменить плейсхолдеры: разработчик, e-mail, сайт, URL политики конфиденциальности.
- [ ] Добавить `[android] package` и `version_code` в `clients/defold/game.project`, проверить `target_sdk_version`.
- [ ] Собрать подписанный AAB в Defold, проверить запуск на реальном Android-устройстве (альбомная и портретная ориентация, сохранение/загрузка, бой).
- [x] Подготовить 5 скриншотов 1920×1080 на английском (`google_play_2026_12/screenshots/`).
- [ ] Загрузить трейлер на YouTube и добавить ссылку.
- [ ] Подготовить иконку 512×512 и feature graphic 1024×500.
- [ ] Заполнить основную карточку на русском и английском (тексты из §3–4).
- [ ] Заполнить App content: рейтинг IARC, Data safety, отсутствие рекламы и покупок, аудитория 13+.
- [ ] Загрузить AAB во внутренний тест, пройти предпроверку Play Console.
- [ ] После проверки — production-релиз.
