# Fails when the C++ copies in clients/defold/sim_ext drift from the engine sources.
# The copies are made by tools/stage_defold/stage_defold.ps1; rerun it after changing any file below.
# Usage: cmake -DREPO=<repo root> -P cmake/check_defold_stage.cmake

set(ext "${REPO}/clients/defold/sim_ext")
set(pairs
    "engine/math/src/geometry.cpp|src/generated_math_geometry.cpp"
    "engine/content/src/json.cpp|src/generated_content_json.cpp"
    "engine/persistence/src/container.cpp|src/generated_persistence_container.cpp"
    "engine/tactics/src/battle.cpp|src/generated_tactics_battle.cpp"
    "games/imperium/scenario/battle_fixture.cpp|src/generated_scenario_battle_fixture.cpp"
    "games/imperium/session/session.cpp|src/generated_session.cpp"
    "engine/content/include/content/json.hpp|include/content/json.hpp"
    "engine/persistence/include/persistence/container.hpp|include/persistence/container.hpp"
    "games/imperium/session/session.hpp|include/session/session.hpp"
    "games/imperium/scenario/battle_fixture.hpp|include/scenario/battle_fixture.hpp"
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

# Scenario bundled with the client.
execute_process(COMMAND ${CMAKE_COMMAND} -E compare_files --ignore-eol
    "${REPO}/content/scenarios/two_fords/two_fords.json" "${REPO}/clients/defold/data/two_fords.json"
    RESULT_VARIABLE diff)
if(NOT diff EQUAL 0)
    list(APPEND stale "clients/defold/data/two_fords.json")
endif()

list(LENGTH pairs checked)
if(stale)
    string(REPLACE ";" "\n  " stale_lines "${stale}")
    message(FATAL_ERROR "sim_ext copies are out of date; run tools/stage_defold/stage_defold.ps1:\n  ${stale_lines}")
endif()
message(STATUS "sim_ext copies match the sources (${checked} files + scenario)")
