# Shared CMake helpers for Imperium targets.

set(SIM_TEST_TARGETS "" CACHE INTERNAL "All registered test executables")

# Applies the project warning set and C++17 requirement to a target.
function(sim_default_options target)
    target_compile_features(${target} PUBLIC cxx_std_17)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
        # Standalone Windows executables with the toolchain runtime linked in.
        get_target_property(_sim_target_type ${target} TYPE)
        if(_sim_target_type STREQUAL "EXECUTABLE" OR _sim_target_type STREQUAL "SHARED_LIBRARY")
            target_link_options(${target} PRIVATE -static)
        endif()
    endif()
endfunction()

# Declares a test executable, links the test harness and registers it in CTest.
function(sim_add_test name)
    add_executable(${name} ${ARGN})
    target_link_libraries(${name} PRIVATE sim_foundation)
    sim_default_options(${name})
    set_target_properties(${name} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
    add_test(NAME ${name} COMMAND ${name})
    set(_tests ${SIM_TEST_TARGETS})
    list(APPEND _tests ${name})
    set(SIM_TEST_TARGETS "${_tests}" CACHE INTERNAL "All registered test executables" FORCE)
endfunction()
