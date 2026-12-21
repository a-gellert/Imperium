# Top-level test aggregation. Individual suites are registered with CTest in their
# module directories; the `sim_tests` target (defined in the root CMakeLists.txt)
# depends on every registered test executable.

# The Defold extension compiles copies of the core sources: they must match the originals.
add_test(NAME defold_stage_in_sync
    COMMAND ${CMAKE_COMMAND} -DREPO=${PROJECT_SOURCE_DIR} -P ${PROJECT_SOURCE_DIR}/cmake/check_defold_stage.cmake)
