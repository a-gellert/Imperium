add_executable(battle_lab main.cpp)
target_link_libraries(battle_lab PRIVATE sim_tactics sim_content)
sim_default_options(battle_lab)

add_test(NAME battle_lab_two_fords_reserve
         COMMAND battle_lab --case two_fords --plan east_reserve --seed 42 --fixtures ${CMAKE_CURRENT_SOURCE_DIR}/fixtures)
add_test(NAME battle_lab_two_fords_advance
         COMMAND battle_lab --case two_fords --plan west_advance --seed 42 --fixtures ${CMAKE_CURRENT_SOURCE_DIR}/fixtures)
