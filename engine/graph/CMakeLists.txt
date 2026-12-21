add_library(sim_graph STATIC src/graph.cpp)
target_include_directories(sim_graph PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(sim_graph PUBLIC sim_foundation)
sim_default_options(sim_graph)
add_library(sim::graph ALIAS sim_graph)

sim_add_test(graph_tests tests/graph_tests.cpp)
target_link_libraries(graph_tests PRIVATE sim_graph)
