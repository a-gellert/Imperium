add_executable(packc main.cpp)
target_link_libraries(packc PRIVATE imperium_game sim_content sim_foundation)
sim_default_options(packc)

add_test(NAME packc_validate_base COMMAND packc validate --package ${CMAKE_SOURCE_DIR}/content/base)
add_test(NAME packc_validate_content COMMAND packc validate --packages ${CMAKE_SOURCE_DIR}/content)
add_test(NAME packc_validate_guard_example COMMAND packc validate --package ${CMAKE_SOURCE_DIR}/content/examples/campanian_guard)
add_test(NAME packc_resolve_guard_profile
         COMMAND packc resolve --packages ${CMAKE_SOURCE_DIR}/tests/fixtures/packages
                 --profile ${CMAKE_SOURCE_DIR}/tests/profiles/guard.json)
add_test(NAME packc_lock_guard_example
         COMMAND packc lock ${CMAKE_SOURCE_DIR}/content/base ${CMAKE_SOURCE_DIR}/content/examples/campanian_guard)
