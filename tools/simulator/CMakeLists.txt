add_executable(simulator main.cpp)
sim_default_options(simulator)
target_link_libraries(simulator PRIVATE imperium_game)
add_test(NAME simulator_italy_first_season COMMAND simulator --scenario italy --seed 42 --seasons 1)
add_test(NAME simulator_italy_full_campaign COMMAND simulator --scenario italy --seed 42 --seasons 16 --json)
add_test(NAME simulator_validate_italy COMMAND simulator --scenario italy --validate)
add_test(NAME simulator_validate_italy_slice COMMAND simulator --scenario italy_slice --validate)
add_test(NAME simulator_italy_save_restore
         COMMAND ${CMAKE_COMMAND}
                 -DSIMULATOR=$<TARGET_FILE:simulator>
                 -DWORK=${CMAKE_CURRENT_BINARY_DIR}
                 -DBASE=${CMAKE_SOURCE_DIR}/content/base
                 -DSCENARIO=italy
                 -P ${CMAKE_CURRENT_SOURCE_DIR}/check_save_restore.cmake)
add_test(NAME simulator_italy_slice_save_restore
         COMMAND ${CMAKE_COMMAND}
                 -DSIMULATOR=$<TARGET_FILE:simulator>
                 -DWORK=${CMAKE_CURRENT_BINARY_DIR}
                 -DBASE=${CMAKE_SOURCE_DIR}/content/base
                 -DSCENARIO=italy_slice
                 -P ${CMAKE_CURRENT_SOURCE_DIR}/check_save_restore.cmake)
add_test(NAME simulator_validate_greece COMMAND simulator --scenario greece --validate)
add_test(NAME simulator_greece_save_restore
         COMMAND ${CMAKE_COMMAND}
                 -DSIMULATOR=$<TARGET_FILE:simulator>
                 -DWORK=${CMAKE_CURRENT_BINARY_DIR}
                 -DBASE=${CMAKE_SOURCE_DIR}/content/base
                 -DSCENARIO=greece
                 -P ${CMAKE_CURRENT_SOURCE_DIR}/check_save_restore.cmake)
add_test(NAME simulator_validate_oikumene COMMAND simulator --scenario oikumene --validate)
add_test(NAME simulator_oikumene_save_restore
         COMMAND ${CMAKE_COMMAND}
                 -DSIMULATOR=$<TARGET_FILE:simulator>
                 -DWORK=${CMAKE_CURRENT_BINARY_DIR}
                 -DBASE=${CMAKE_SOURCE_DIR}/content/base
                 -DSCENARIO=oikumene
                 -P ${CMAKE_CURRENT_SOURCE_DIR}/check_save_restore.cmake)
