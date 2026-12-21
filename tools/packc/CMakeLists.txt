add_executable(packc main.cpp)
target_link_libraries(packc PRIVATE sim_content sim_foundation)
sim_default_options(packc)

add_test(NAME packc_validate_base COMMAND packc validate --package ${CMAKE_SOURCE_DIR}/content/base)
add_test(NAME packc_validate_content COMMAND packc validate --packages ${CMAKE_SOURCE_DIR}/content)
