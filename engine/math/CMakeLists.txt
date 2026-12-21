add_library(sim_math STATIC src/geometry.cpp)
target_include_directories(sim_math PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(sim_math PUBLIC sim_foundation)
sim_default_options(sim_math)
add_library(sim::math ALIAS sim_math)

sim_add_test(math_tests tests/math_tests.cpp)
target_link_libraries(math_tests PRIVATE sim_math)
