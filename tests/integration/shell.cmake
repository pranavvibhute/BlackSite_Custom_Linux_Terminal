cmake_minimum_required(VERSION 3.25)

function(check_command status expected_output expected_error command)
    execute_process(
        COMMAND "${BLACKSITE}" -c "${command}"
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error TIMEOUT 5)
    if(NOT result STREQUAL status OR NOT output STREQUAL expected_output OR NOT error MATCHES "${expected_error}")
        message(FATAL_ERROR "Command '${command}' returned ${result}; stdout=[${output}]; stderr=[${error}]")
    endif()
endfunction()

check_command(0 "two words\n" "^$" [=[printf '%s\n' "two words"]=])
check_command(1 "" "^$" "/bin/false")
check_command(127 "" "blacksite: blacksite-test-unknown-program:" "blacksite-test-unknown-program")
check_command(2 "" "unterminated quote" "printf 'bad")
check_command(0 "a" "^$" "printf a | cat | cat")
check_command(2 "" "usage: exit" "exit 256")
check_command(42 "" "^$" "exit 42")
check_command(143 "" "^$" [=[/bin/sh -c 'kill -TERM $$']=])

file(MAKE_DIRECTORY "${TEST_DIR}/directory with spaces")
file(WRITE "${TEST_DIR}/script.bs" [=[
cd 'directory with spaces'
pwd
export BLACKSITE_TEST_VALUE='value with spaces'
printenv BLACKSITE_TEST_VALUE
unset BLACKSITE_TEST_VALUE
printenv BLACKSITE_TEST_VALUE
# Exit preserves the failed printenv status.
exit
printf never
]=])
execute_process(
    COMMAND "${BLACKSITE}" "${TEST_DIR}/script.bs" WORKING_DIRECTORY "${TEST_DIR}"
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error TIMEOUT 5)
if(NOT result STREQUAL "1" OR NOT output STREQUAL "${TEST_DIR}/directory with spaces\nvalue with spaces\n"
   OR NOT error STREQUAL "")
    message(FATAL_ERROR "Script returned ${result}; stdout=[${output}]; stderr=[${error}]")
endif()

file(WRITE "${TEST_DIR}/stdin.bs" "head -c 3\nABCprintf ' then shell\\n'")
execute_process(
    COMMAND "${BLACKSITE}" INPUT_FILE "${TEST_DIR}/stdin.bs"
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error TIMEOUT 5)
if(NOT result STREQUAL "0" OR NOT output STREQUAL "ABC then shell\n" OR NOT error STREQUAL "")
    message(FATAL_ERROR "Stdin returned ${result}; stdout=[${output}]; stderr=[${error}]")
endif()

file(WRITE "${TEST_DIR}/input" "pipeline data")
check_command(0 "" "^$" "cat < '${TEST_DIR}/input' | cat > '${TEST_DIR}/output'")
check_command(0 "" "^$" "printf extra >> '${TEST_DIR}/output'")
check_command(0 "pipeline dataextra" "^$" "cat '${TEST_DIR}/output'")
check_command(0 "x" "^$" "yes x | head -c 1")
check_command(1 "" "^$" "true | false")

file(WRITE "${TEST_DIR}/builtin.bs" "cd '${TEST_DIR}' > builtin-output\npwd >> builtin-output\npwd\ncat builtin-output\n")
execute_process(
    COMMAND "${BLACKSITE}" "${TEST_DIR}/builtin.bs"
    WORKING_DIRECTORY "${TEST_DIR}"
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error TIMEOUT 5)
if(NOT result STREQUAL "0" OR NOT output STREQUAL "${TEST_DIR}\n${TEST_DIR}\n" OR NOT error STREQUAL "")
    message(FATAL_ERROR "Built-in redirection returned ${result}, stdout=[${output}], stderr=[${error}]")
endif()
check_command(1 "" "^$" "cd '${TEST_DIR}/missing' 2> '${TEST_DIR}/builtin-error'")
file(READ "${TEST_DIR}/builtin-error" builtin_error)
if(NOT builtin_error MATCHES "blacksite: cd:")
    message(FATAL_ERROR "Built-in stderr was not redirected")
endif()

check_command(7 "" "^$" "printf x | exit 7")
file(WRITE "${TEST_DIR}/builtin-pipeline.bs" "pwd | cat\ncd / | cat\npwd\nexit 7 | cat\nprintf alive")
execute_process(
    COMMAND "${BLACKSITE}" "${TEST_DIR}/builtin-pipeline.bs"
    WORKING_DIRECTORY "${TEST_DIR}"
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error TIMEOUT 5)
if(NOT result STREQUAL "0" OR NOT output STREQUAL "${TEST_DIR}\n${TEST_DIR}\nalive" OR NOT error STREQUAL "")
    message(FATAL_ERROR "Built-in pipeline returned ${result}, stdout=[${output}], stderr=[${error}]")
endif()

check_command(0 "yes" "^$" "false && printf bad || printf yes")
check_command(0 "abc" "^$" "printf a | cat && printf b; printf c;")
check_command(7 "before" "^$" "printf before; exit 7; printf after")
check_command(1 "" "^$" "false && printf skipped")
check_command(2 "" "expected a pipeline" "printf skipped; true &&")

check_command(0 "<a b!>|<$BLACKSITE_VAR>|<$BLACKSITE_VAR>|<>|<1>" "^$"
    [=[unset BLACKSITE_MISSING; export BLACKSITE_VAR='a b'; false; printf '<%s>|<%s>|<%s>|<%s>|<%s>' "${BLACKSITE_VAR}!" '$BLACKSITE_VAR' "\$BLACKSITE_VAR" "$BLACKSITE_MISSING" "$?"]=])

file(WRITE "${TEST_DIR}/expand-a.txt" "")
file(WRITE "${TEST_DIR}/expand-b.txt" "")
check_command(0 "${TEST_DIR}\n" "^$" "export HOME='${TEST_DIR}'; printf '%s\\n' ~")
check_command(0 "${TEST_DIR}/expand-a.txt\n${TEST_DIR}/expand-b.txt\n" "^$"
    "printf '%s\\n' '${TEST_DIR}'/expand-?.txt")
check_command(0 "*\n" "^$" [=[printf '%s\n' "*"]=])
check_command(1 "" "ambiguous redirection" "printf ignored > '${TEST_DIR}'/expand-*.txt")
