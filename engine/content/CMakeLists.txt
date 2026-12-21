add_library(sim_content STATIC
    src/json.cpp
    src/version.cpp
    src/manifest.cpp
    src/resolver.cpp
)
target_include_directories(sim_content PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(sim_content PUBLIC sim_foundation)
sim_default_options(sim_content)
add_library(sim::content ALIAS sim_content)

sim_add_test(content_tests tests/content_tests.cpp)
target_link_libraries(content_tests PRIVATE sim_content)
target_compile_definitions(content_tests PRIVATE SIM_TESTS_DIR="${CMAKE_SOURCE_DIR}/tests")
