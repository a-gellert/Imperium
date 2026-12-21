add_library(sim_foundation STATIC
    src/rng.cpp
    src/sha256.cpp
    src/test_registry.cpp
)
target_include_directories(sim_foundation PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
sim_default_options(sim_foundation)
add_library(sim::foundation ALIAS sim_foundation)

sim_add_test(foundation_tests tests/foundation_tests.cpp)
target_link_libraries(foundation_tests PRIVATE sim_foundation)
