# Плейтест: 1000 партий (`italy_slice`)

Дата: 2026-12-22. Сценарий: `content/scenarios/italy_slice/italy_slice.json` (30 провинций, 6 стран, 60 сезонов, победа по славе/ранняя победа). Зёрна 1..1000, Рим: `consular` (под ИИ, как и остальные страны), потоков: 8. Время прогона: 432.9 с (2.3 партий/с).

Воспроизведение: `node tools/balance/playtest.js --seeds 1000 --seed-start 1 --rome consular --jobs 8` (бинарник `simulator`, 60 сезонов).

## Сводка

| Показатель | Значение |
|---|---|
| Партий сыграно | 1000 |
| Завершено (`finished=1`) | 1000 |
| Незавершённых | 0 |
| Досрочных побед (`early_victory`) | 5 (0.5%) |
| Побед по славе (`glory`) | 968 (96.8%) |
| Досрочное завершение — исключение игрока (`elimination`) | 27 (2.7%) |
| Сезонов сыграно: среднее / мин / макс | 59.6 / 23 / 60 |
| Ничьих за первое место по славе | 13 |
| Уникальных контрольных сумм | 1000 из 1000 |
| Ошибок симулятора | 0 |

## Итоги по странам

| Страна | Победы | Доля побед | Победы по славе | Досрочные победы | Победы по исключению | Ср. слава | Макс. слава | Ср. земель (из 30) | Ср. казна | Ср. уровни построек | Ср. процветание | Ср. согласие | Ср. авторитет | Ср. полков | Исключена (партий) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| rome | 119 | 11.9% | 119 | 0 | 0 | 171.4 | 347 | 3.6 | 376.4 | 64.8 | 118.4 | 53.4 | 52.1 | 16.7 | 27 |
| etruria | 118 | 11.8% | 117 | 0 | 1 | 197.1 | 327 | 5.1 | 579.1 | 89.7 | 127.9 | 55.3 | 54.2 | 23.3 | 0 |
| samnium | 398 | 39.8% | 370 | 5 | 23 | 220.1 | 449 | 5.8 | 448.0 | 89.9 | 105.9 | 55.1 | 52.6 | 23.9 | 0 |
| lucania | 110 | 11.0% | 109 | 0 | 1 | 180.5 | 306 | 4.9 | 471.8 | 78.2 | 127.6 | 58.8 | 52.4 | 22.7 | 0 |
| tarentum | 194 | 19.4% | 194 | 0 | 0 | 218.1 | 362 | 5.6 | 1177.9 | 94.6 | 143.7 | 55.7 | 53.1 | 28.4 | 0 |
| senones | 61 | 6.1% | 59 | 0 | 2 | 174.4 | 371 | 4.9 | 439.4 | 77.8 | 112.5 | 57.2 | 48.2 | 23.4 | 0 |

Победа по исключению (`elimination`) засчитывается лидеру по славе, когда страна-игрок теряет все провинции;
досрочная победа (`early_victory`) — 4 из 6 региональных столиц 8 сезонов подряд. В этом прогоне страна-игрок — Рим.

## Частота событий (всего за прогон)

| Событие | Всего | На партию |
|---|---:|---:|
| glory | 190337 | 190.3 |
| replenish | 160475 | 160.5 |
| trade_paid | 135502 | 135.5 |
| season | 118220 | 118.2 |
| recruit_done | 108762 | 108.8 |
| retreat | 91436 | 91.4 |
| rite | 83392 | 83.4 |
| build_order | 65447 | 65.4 |
| build_done | 62779 | 62.8 |
| embassy_by | 58358 | 58.4 |
| battle | 56936 | 56.9 |
| authority | 53011 | 53.0 |
| trade_ended | 48353 | 48.4 |
| trade_by | 45469 | 45.5 |
| trade_blocked | 39104 | 39.1 |
| gift | 36525 | 36.5 |
| law_passed | 33641 | 33.6 |
| capture | 32062 | 32.1 |
| pol_event | 28597 | 28.6 |
| trait | 24641 | 24.6 |
| ruler | 19157 | 19.2 |
| market | 18909 | 18.9 |
| military_losses | 15875 | 15.9 |
| pact | 14343 | 14.3 |
| rite_ended | 12819 | 12.8 |
| recruit_order | 12780 | 12.8 |
| reform_done | 12780 | 12.8 |
| trade_signed | 10927 | 10.9 |
| war_declared | 10555 | 10.6 |
| marriage | 10289 | 10.3 |
| embassy | 9769 | 9.8 |
| came_of_age | 9183 | 9.2 |
| demand | 7359 | 7.4 |
| ambition | 6964 | 7.0 |
| treaty | 5733 | 5.7 |
| hunger | 4918 | 4.9 |
| died | 4737 | 4.7 |
| demand_failed | 4570 | 4.6 |
| call_to_arms | 4499 | 4.5 |
| treaty_white | 4424 | 4.4 |
| peace_gold | 4208 | 4.2 |
| build_cancelled_by_cession | 4101 | 4.1 |
| guarantee | 3741 | 3.7 |
| plot | 2917 | 2.9 |
| grain_bought | 2723 | 2.7 |
| trade_cancelled_by_war | 2674 | 2.7 |
| demand_met | 2160 | 2.2 |
| claim_by | 1952 | 2.0 |
| alliance_by | 1445 | 1.4 |
| coalition | 1329 | 1.3 |
| trade_missed | 1086 | 1.1 |
| finished | 1000 | 1.0 |
| vassal | 991 | 1.0 |
| civil_strife | 861 | 0.9 |
| alliance | 828 | 0.8 |
| recruit_cancelled_by_cession | 772 | 0.8 |
| coalition_over | 551 | 0.6 |
| freedom_war | 353 | 0.4 |
| unrest | 290 | 0.3 |
| claim | 245 | 0.2 |
| loan_taken | 145 | 0.1 |
| uprising | 118 | 0.1 |
| loan_repaid | 105 | 0.1 |
| uprising_crushed | 77 | 0.1 |
| mercenaries_left | 60 | 0.1 |
| law_failed | 49 | 0.0 |
| deaths_unallocated | 13 | 0.0 |
| encounter_skipped | 7 | 0.0 |
| surrender | 6 | 0.0 |

## Полки в конце партии (в среднем на партию)

| Полк | Полков на партию |
|---|---:|
| spearmen | 15.4 |
| light_cavalry | 12.5 |
| hoplites | 12.1 |
| slingers | 10.9 |
| heavy_infantry | 8.5 |
| balearic_slingers | 6.3 |
| pikemen | 5.8 |
| cretan_archers | 5.5 |
| numidian_cavalry | 5.5 |
| iberian_swordsmen | 5.5 |
| scythian_archers | 5.1 |
| militia | 5.0 |
| war_elephants | 4.4 |
| javelineers | 4.3 |
| samnite_warriors | 4.3 |
| archers | 3.7 |
| gaesatae | 3.5 |
| swordsmen | 3.2 |
| shock_cavalry | 3.0 |
| mountain_infantry | 2.6 |
| hastati | 2.4 |
| bodyguard | 2.2 |
| horse_archers | 1.8 |
| peltasts | 1.6 |
| chariots | 1.1 |
| noble_cavalry | 1.0 |
| velites | 0.5 |
| principes | 0.3 |
| triarii | 0.3 |
| war_dogs | 0.1 |

## Реформы, строй и законы (доля стран-партий, %)

| Реформа | Доля |
|---|---:|
| coinage | 100.0% |
| drill | 100.0% |
| census | 100.0% |
| military_roads | 100.0% |
| crop_rotation | 99.9% |
| priesthood | 99.9% |
| engineering | 99.8% |
| siegecraft | 99.6% |
| navigation | 99.4% |
| professional_army | 98.8% |
| tolerance | 92.6% |
| citizenship | 78.2% |
| public_games | 54.6% |
| land_survey | 49.7% |
| veterans | 45.7% |

| Строй в конце | Стран-партий |
|---|---:|
| republic | 1831 |
| league | 1422 |
| chieftain | 1106 |
| oligarchy | 1031 |
| democracy | 610 |

| Закон (вариант) в конце | Стран-партий |
|---|---:|
| land=1 | 3558 |
| trade=2 | 3340 |
| army=1 | 3231 |
| courts=2 | 2961 |
| citizens=1 | 2915 |
| faith=1 | 2891 |
| citizens=2 | 2530 |
| courts=1 | 2304 |
| army=2 | 2103 |
| faith=2 | 1893 |
| constitution=0 | 1831 |
| land=2 | 1613 |
| trade=1 | 1469 |
| constitution=1 | 1422 |
| faith=0 | 1216 |
| trade=0 | 1191 |
| constitution=4 | 1106 |
| constitution=2 | 1031 |
| land=0 | 829 |
| courts=0 | 735 |
| army=0 | 666 |
| constitution=3 | 610 |
| citizens=0 | 555 |

## Черты правителей в конце (всего)

| Черта | Всего |
|---|---:|
| drillmaster | 18209 |
| marcher | 17324 |
| administrator | 11416 |
| victor | 8203 |
| highlander | 7265 |
| stormer | 6719 |
| diplomat | 6680 |
| drunkard | 6149 |
| statesman | 5931 |
| seer | 5363 |
| scarred | 4478 |
| financier | 4192 |
| tyrant | 3927 |
| timid | 2635 |
| embezzler | 2093 |
| hardy | 2057 |
| horseman | 1749 |
| tactician | 329 |

