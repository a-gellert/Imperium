cmake_minimum_required(VERSION 3.24)
project(Imperium VERSION 0.2.0 LANGUAGES CXX)

option(BUILD_IMPERIUM "Build Imperium game targets that need games/ and content/" ON)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)

include(cmake/compiler.cmake)
enable_testing()

# Foundation libraries (no dependency on games/ or content/).
add_subdirectory(engine/foundation)
add_subdirectory(engine/math)
add_subdirectory(engine/graph)
add_subdirectory(engine/content)
add_subdirectory(engine/persistence)
add_subdirectory(engine/modifiers)

# Domain cores. StrategyCore and TacticsCore are independent of each other.
add_subdirectory(engine/strategy)
add_subdirectory(engine/tactics)

# Autonomous tools available with BUILD_IMPERIUM=OFF.
add_subdirectory(tools/battle_lab)
add_subdirectory(tools/strategy_lab)

if(BUILD_IMPERIUM)
    add_subdirectory(games/imperium)
    add_subdirectory(tools/packc)
    add_subdirectory(tools/simulator)
    add_subdirectory(tests)
else()
    message(STATUS "BUILD_IMPERIUM=OFF: game targets, content, packc and simulator are disabled")
endif()

if(SIM_TEST_TARGETS)
    add_custom_target(sim_tests DEPENDS ${SIM_TEST_TARGETS})
    message(STATUS "Registered test targets: ${SIM_TEST_TARGETS}")
endif()
