add_library(sim_modifiers STATIC src/modifiers.cpp)
target_include_directories(sim_modifiers PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(sim_modifiers PUBLIC sim_foundation)
sim_default_options(sim_modifiers)
add_library(sim::modifiers ALIAS sim_modifiers)

sim_add_test(modifiers_tests tests/modifiers_tests.cpp)
target_link_libraries(modifiers_tests PRIVATE sim_modifiers)
