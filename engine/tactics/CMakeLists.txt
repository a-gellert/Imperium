add_library(sim_tactics STATIC src/battle.cpp)
target_include_directories(sim_tactics PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(sim_tactics PUBLIC sim_foundation sim_math sim_modifiers)
sim_default_options(sim_tactics)
add_library(sim::tactics ALIAS sim_tactics)

sim_add_test(tactics_tests tests/battle_tests.cpp)
target_link_libraries(tactics_tests PRIVATE sim_tactics)
