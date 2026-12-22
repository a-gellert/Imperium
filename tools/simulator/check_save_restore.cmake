# Checks that saving after 8 seasons and restoring for the remaining 8 seasons
# reaches the same campaign checksum as one direct 16-season simulator run.

foreach(var SIMULATOR WORK BASE)
    if(NOT DEFINED ${var})
        message(FATAL_ERROR "check_save_restore.cmake: missing -D${var}=...")
    endif()
endforeach()

if(NOT DEFINED SCENARIO)
    set(SCENARIO "italy")
endif()
if(NOT DEFINED SEASONS)
    set(SEASONS 16)
endif()
if(NOT DEFINED SPLIT)
    set(SPLIT 8)
endif()
math(EXPR REST "${SEASONS} - ${SPLIT}")

set(SAVE_FILE "${WORK}/sim_save_restore_${SCENARIO}.bin")
file(REMOVE "${SAVE_FILE}")

# a) Direct full run.
execute_process(
    COMMAND "${SIMULATOR}" --scenario "${SCENARIO}" --seed 42 --seasons ${SEASONS} --content "${BASE}"
    RESULT_VARIABLE direct_rc
    OUTPUT_VARIABLE direct_out
    ERROR_VARIABLE direct_err)
if(NOT direct_rc EQUAL 0)
    message(FATAL_ERROR "direct run failed (${direct_rc}):\n${direct_out}\n${direct_err}")
endif()
if(NOT direct_out MATCHES "checksum=(0x[0-9a-fA-F]+)")
    message(FATAL_ERROR "direct run printed no checksum:\n${direct_out}\n${direct_err}")
endif()
set(direct_checksum "${CMAKE_MATCH_1}")

# b) First SPLIT seasons, saving the snapshot.
execute_process(
    COMMAND "${SIMULATOR}" --scenario "${SCENARIO}" --seed 42 --seasons ${SPLIT} --content "${BASE}" --save "${SAVE_FILE}"
    RESULT_VARIABLE save_rc
    OUTPUT_VARIABLE save_out
    ERROR_VARIABLE save_err)
if(NOT save_rc EQUAL 0)
    message(FATAL_ERROR "saving run failed (${save_rc}):\n${save_out}\n${save_err}")
endif()
if(NOT save_out MATCHES "checksum=(0x[0-9a-fA-F]+)")
    message(FATAL_ERROR "saving run printed no checksum:\n${save_out}\n${save_err}")
endif()
set(first_checksum "${CMAKE_MATCH_1}")
if(first_checksum STREQUAL "")
    message(FATAL_ERROR "saving run printed an empty checksum")
endif()
if(NOT EXISTS "${SAVE_FILE}")
    message(FATAL_ERROR "saving run did not write ${SAVE_FILE}")
endif()
file(SIZE "${SAVE_FILE}" save_size)
if(save_size EQUAL 0)
    message(FATAL_ERROR "saving run wrote an empty snapshot ${SAVE_FILE}")
endif()

# c) Restore the snapshot and play the remaining seasons.
execute_process(
    COMMAND "${SIMULATOR}" --load "${SAVE_FILE}" --seasons ${REST} --content "${BASE}"
    RESULT_VARIABLE load_rc
    OUTPUT_VARIABLE load_out
    ERROR_VARIABLE load_err)
if(NOT load_rc EQUAL 0)
    message(FATAL_ERROR "restored run failed (${load_rc}):\n${load_out}\n${load_err}")
endif()
if(NOT load_out MATCHES "checksum=(0x[0-9a-fA-F]+)")
    message(FATAL_ERROR "restored run printed no checksum:\n${load_out}\n${load_err}")
endif()
set(restored_checksum "${CMAKE_MATCH_1}")

if(NOT restored_checksum STREQUAL direct_checksum)
    message(FATAL_ERROR
        "save/restore checksum mismatch: direct=${direct_checksum} split=${first_checksum} -> restored=${restored_checksum}\n"
        "direct output:\n${direct_out}\nrestored output:\n${load_out}")
endif()

# Restoring a snapshot must not re-count events already present in its journal.
foreach(run direct save load)
    if(NOT "${${run}_out}" MATCHES "  events [^\r\n]* season=([0-9]+)")
        message(FATAL_ERROR "missing season event count in ${run} run")
    endif()
    set(${run}_markers "${CMAKE_MATCH_1}")
endforeach()
math(EXPR total_markers "${save_markers} + ${load_markers}")
if(NOT total_markers EQUAL direct_markers OR direct_markers GREATER SEASONS)
    message(FATAL_ERROR "season events counted twice: direct=${direct_markers}, split=${total_markers}")
endif()

message(STATUS "save/restore matches direct: ${direct_checksum} (split ${first_checksum} -> ${restored_checksum})")
