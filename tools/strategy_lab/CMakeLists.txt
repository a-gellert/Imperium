add_executable(strategy_lab main.cpp)
target_link_libraries(strategy_lab PRIVATE sim_strategy)
sim_default_options(strategy_lab)

add_test(NAME strategy_lab_swap_attacker COMMAND strategy_lab --case swap --outcome attacker_wins)
add_test(NAME strategy_lab_swap_defender COMMAND strategy_lab --case swap --outcome defender_wins)
add_test(NAME strategy_lab_swap_draw COMMAND strategy_lab --case swap --outcome draw)
