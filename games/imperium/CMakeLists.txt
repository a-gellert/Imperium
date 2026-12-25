# imperium_game: game-domain modules of Imperium (one target for now, architecture §2).
add_library(imperium_game STATIC
    codecs/catalog.cpp
    codecs/package_source.cpp
    codecs/package_lock.cpp
    codecs/locales.cpp
    battle_rules/adapter.cpp
    scenario/battle_fixture.cpp
    scenario/events_runtime.cpp
    scenario/events.cpp
    scenario/game_content.cpp
    campaign/campaign_load.cpp
    campaign/campaign_rules.cpp
    campaign/campaign_phases.cpp
    campaign/campaign_battle.cpp
    campaign/campaign_stage5.cpp
    campaign/campaign_ai.cpp
    campaign/campaign_realm.cpp
    campaign/campaign_politics.cpp
    campaign/campaign_laws.cpp
    campaign/campaign_leaders.cpp
    campaign/campaign_naval.cpp
    campaign/campaign_schism.cpp
    campaign/campaign_generations.cpp
    campaign/campaign_gifts.cpp
    campaign/campaign_assault.cpp
    campaign/campaign_diplomacy.cpp
    campaign/campaign_io.cpp
    session/session.cpp
)
target_include_directories(imperium_game PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(imperium_game PUBLIC sim_foundation sim_content sim_strategy sim_tactics sim_persistence)
target_compile_definitions(imperium_game PUBLIC IMPERIUM_CONTENT_DIR="${CMAKE_SOURCE_DIR}/content")
sim_default_options(imperium_game)
add_library(sim::imperium ALIAS imperium_game)

sim_add_test(imperium_tests tests/imperium_tests.cpp)
target_link_libraries(imperium_tests PRIVATE imperium_game)

set(SIM_TEST_PARTS 8)
sim_add_test(campaign_tests tests/campaign_tests.cpp)
unset(SIM_TEST_PARTS)
target_link_libraries(campaign_tests PRIVATE imperium_game)
