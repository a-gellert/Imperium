add_executable(simulator main.cpp)
sim_default_options(simulator)
target_link_libraries(simulator PRIVATE imperium_game)
