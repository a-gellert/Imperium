add_library(sim_strategy STATIC
    src/ledger.cpp
    src/world.cpp
)
target_include_directories(sim_strategy PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(sim_strategy PUBLIC sim_foundation sim_graph sim_modifiers)
sim_default_options(sim_strategy)
add_library(sim::strategy ALIAS sim_strategy)

sim_add_test(strategy_tests tests/strategy_tests.cpp)
target_link_libraries(strategy_tests PRIVATE sim_strategy)
