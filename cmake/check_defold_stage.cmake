# Fails when the C++ copies in clients/defold/sim_ext drift from the engine sources.
# The copies are made by tools/stage_defold/stage_defold.ps1; rerun it after changing any file below.
# Usage: cmake -DREPO=<repo root> -P cmake/check_defold_stage.cmake
cmake_minimum_required(VERSION 3.24)

set(ext "${REPO}/clients/defold/sim_ext")
set(pairs
    "engine/foundation/src/rng.cpp|src/generated_foundation_rng.cpp"
    "engine/math/src/geometry.cpp|src/generated_math_geometry.cpp"
    "engine/graph/src/graph.cpp|src/generated_graph.cpp"
    "engine/strategy/src/ledger.cpp|src/generated_strategy_ledger.cpp"
    "engine/strategy/src/world.cpp|src/generated_strategy_world.cpp"
    "engine/content/src/json.cpp|src/generated_content_json.cpp"
    "engine/persistence/src/container.cpp|src/generated_persistence_container.cpp"
    "engine/tactics/src/battle.cpp|src/generated_tactics_battle.cpp"
    "games/imperium/scenario/battle_fixture.cpp|src/generated_scenario_battle_fixture.cpp"
    "games/imperium/scenario/events_runtime.cpp|src/generated_scenario_events_runtime.cpp"
    "games/imperium/campaign/campaign_load.cpp|src/generated_campaign_load.cpp"
    "games/imperium/campaign/campaign_rules.cpp|src/generated_campaign_rules.cpp"
    "games/imperium/campaign/campaign_phases.cpp|src/generated_campaign_phases.cpp"
    "games/imperium/campaign/campaign_battle.cpp|src/generated_campaign_battle.cpp"
    "games/imperium/campaign/campaign_stage5.cpp|src/generated_campaign_stage5.cpp"
    "games/imperium/campaign/campaign_ai.cpp|src/generated_campaign_ai.cpp"
    "games/imperium/campaign/campaign_realm.cpp|src/generated_campaign_realm.cpp"
    "games/imperium/campaign/campaign_politics.cpp|src/generated_campaign_politics.cpp"
    "games/imperium/campaign/campaign_laws.cpp|src/generated_campaign_laws.cpp"
    "games/imperium/campaign/campaign_leaders.cpp|src/generated_campaign_leaders.cpp"
    "games/imperium/campaign/campaign_naval.cpp|src/generated_campaign_naval.cpp"
    "games/imperium/campaign/campaign_schism.cpp|src/generated_campaign_schism.cpp"
    "games/imperium/campaign/campaign_gifts.cpp|src/generated_campaign_gifts.cpp"
    "games/imperium/campaign/campaign_generations.cpp|src/generated_campaign_generations.cpp"
    "games/imperium/campaign/campaign_assault.cpp|src/generated_campaign_assault.cpp"
    "games/imperium/campaign/campaign_diplomacy.cpp|src/generated_campaign_diplomacy.cpp"
    "games/imperium/campaign/campaign_io.cpp|src/generated_campaign_io.cpp"
    "games/imperium/session/session.cpp|src/generated_session.cpp"
    "engine/graph/include/graph/graph.hpp|include/graph/graph.hpp"
    "engine/strategy/include/strategy/ledger.hpp|include/strategy/ledger.hpp"
    "engine/strategy/include/strategy/world.hpp|include/strategy/world.hpp"
    "engine/content/include/content/json.hpp|include/content/json.hpp"
    "engine/persistence/include/persistence/container.hpp|include/persistence/container.hpp"
    "games/imperium/session/session.hpp|include/session/session.hpp"
    "games/imperium/scenario/battle_fixture.hpp|include/scenario/battle_fixture.hpp"
    "games/imperium/scenario/events_runtime.hpp|include/scenario/events_runtime.hpp"
    "games/imperium/campaign/campaign.hpp|include/campaign/campaign.hpp"
    "games/imperium/campaign/campaign_internal.hpp|include/campaign/campaign_internal.hpp"
)
# Whole header trees copied by the stage script.
foreach(dir foundation math tactics)
    file(GLOB headers RELATIVE "${REPO}/engine/${dir}/include/${dir}" "${REPO}/engine/${dir}/include/${dir}/*.hpp")
    foreach(h ${headers})
        list(APPEND pairs "engine/${dir}/include/${dir}/${h}|include/${dir}/${h}")
    endforeach()
endforeach()

set(stale "")
foreach(pair ${pairs})
    string(REPLACE "|" ";" parts "${pair}")
    list(GET parts 0 from)
    list(GET parts 1 to)
    if(NOT EXISTS "${ext}/${to}")
        list(APPEND stale "${to} (missing)")
        continue()
    endif()
    execute_process(COMMAND ${CMAKE_COMMAND} -E compare_files --ignore-eol "${REPO}/${from}" "${ext}/${to}"
        RESULT_VARIABLE diff)
    if(NOT diff EQUAL 0)
        list(APPEND stale "${to}")
    endif()
endforeach()

# Scenarios bundled with the client.
foreach(scenario italy_slice greece oikumene)
    execute_process(COMMAND ${CMAKE_COMMAND} -E compare_files --ignore-eol
        "${REPO}/content/scenarios/${scenario}/${scenario}.json" "${REPO}/clients/defold/data/${scenario}.json"
        RESULT_VARIABLE diff)
    if(NOT diff EQUAL 0)
        list(APPEND stale "clients/defold/data/${scenario}.json")
    endif()
endforeach()

# Base package locale texts bundled for the client HUD.
foreach(lang en ru es pt de fr it ja ko zh)
    execute_process(COMMAND ${CMAKE_COMMAND} -E compare_files --ignore-eol
        "${REPO}/content/base/locales/${lang}.json" "${REPO}/clients/defold/data/locales/${lang}.json"
        RESULT_VARIABLE diff)
    if(NOT diff EQUAL 0)
        list(APPEND stale "clients/defold/data/locales/${lang}.json")
    endif()
endforeach()

# Stale generated sources (present in sim_ext/src but no longer in the generated manifest).
file(GLOB generated RELATIVE "${ext}/src" "${ext}/src/generated_*.cpp")
set(expected "")
foreach(pair ${pairs})
    string(REPLACE "|" ";" parts "${pair}")
    list(GET parts 1 to)
    if(to MATCHES "^src/generated_")
        string(REPLACE "src/" "" to "${to}")
        list(APPEND expected "${to}")
    endif()
endforeach()
foreach(g ${generated})
    if(NOT g IN_LIST expected)
        list(APPEND stale "src/${g} (stale generated source)")
    endif()
endforeach()

list(LENGTH pairs checked)
if(stale)
    string(REPLACE ";" "\n  " stale_lines "${stale}")
    message(FATAL_ERROR "sim_ext copies are out of date; run tools/stage_defold/stage_defold.ps1:\n  ${stale_lines}")
endif()
message(STATUS "sim_ext copies match the sources (${checked} files + scenarios)")
