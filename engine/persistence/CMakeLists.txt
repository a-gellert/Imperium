add_library(sim_persistence STATIC src/container.cpp)
target_include_directories(sim_persistence PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(sim_persistence PUBLIC sim_foundation)
sim_default_options(sim_persistence)
add_library(sim::persistence ALIAS sim_persistence)

sim_add_test(persistence_tests tests/persistence_tests.cpp)
target_link_libraries(persistence_tests PRIVATE sim_persistence)
