if(NOT DEFINED PROGRAM OR PROGRAM STREQUAL "")
    message(FATAL_ERROR "PROGRAM must name the executable under test")
endif()
if(NOT DEFINED EXPECTED_EXIT_CODE OR EXPECTED_EXIT_CODE STREQUAL "")
    message(FATAL_ERROR "EXPECTED_EXIT_CODE must be supplied")
endif()

execute_process(
    COMMAND "${PROGRAM}" ${ARGUMENTS}
    RESULT_VARIABLE actual_exit_code
    OUTPUT_VARIABLE captured_stdout
    ERROR_VARIABLE captured_stderr
)

if(NOT "${actual_exit_code}" STREQUAL "${EXPECTED_EXIT_CODE}")
    message(FATAL_ERROR
        "Expected exit code ${EXPECTED_EXIT_CODE}, got '${actual_exit_code}'.\\n"
        "stdout: ${captured_stdout}\\n"
        "stderr: ${captured_stderr}")
endif()
