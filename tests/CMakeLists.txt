if(TARGET blacksite_experiment_link)
    add_test(NAME experiment.link COMMAND blacksite_experiment_link)
    set_tests_properties(experiment.link PROPERTIES PASS_REGULAR_EXPRESSION "square[(]7[)] = 49")
    add_test(NAME experiment.memory COMMAND blacksite_experiment_memory)
    set_tests_properties(experiment.memory PROPERTIES PASS_REGULAR_EXPRESSION "Moved-from owner is empty: true")
endif()

if(TARGET blacksite_experiment_process)
    foreach(experiment IN ITEMS process exec mapping)
        add_test(NAME experiment.${experiment} COMMAND blacksite_experiment_${experiment})
        set_tests_properties(experiment.${experiment} PROPERTIES TIMEOUT 10)
    endforeach()
endif()

add_executable(blacksite_syntax_checks unit/syntax_checks.cpp)
target_link_libraries(blacksite_syntax_checks PRIVATE blacksite_shell_syntax)
foreach(case IN ITEMS arguments comments malformed operators)
    add_test(NAME shell.syntax.${case} COMMAND blacksite_syntax_checks ${case})
endforeach()

if(TARGET blacksite)
    add_test(NAME shell.native
        COMMAND "${CMAKE_COMMAND}" "-DBLACKSITE=$<TARGET_FILE:blacksite>"
            "-DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/shell-fixtures"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/integration/shell.cmake")
    set_tests_properties(shell.native PROPERTIES TIMEOUT 20)
endif()

if(BLACKSITE_GOOGLETEST)
    find_package(GTest REQUIRED)
    include(GoogleTest)
    if(TARGET blacksite_resources)
        add_executable(blacksite_resource_tests unit/unique_fd_test.cpp)
        target_link_libraries(blacksite_resource_tests PRIVATE blacksite_resources GTest::gtest_main)
        gtest_discover_tests(blacksite_resource_tests DISCOVERY_MODE PRE_TEST)
    endif()
endif()

if(TARGET blacksite)
    find_package(Python3 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME shell.interactive COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/integration/interactive_shell.py" "$<TARGET_FILE:blacksite>")
        set_tests_properties(shell.interactive PROPERTIES TIMEOUT 20)
    endif()
endif()

if(TARGET blacksite_system)
    add_executable(blacksite_system_checks unit/system_checks.cpp)
    target_link_libraries(blacksite_system_checks PRIVATE blacksite_system)
    add_test(NAME system.fixtures COMMAND blacksite_system_checks)
    set_tests_properties(system.fixtures PROPERTIES TIMEOUT 25)
    if(Python3_Interpreter_FOUND)
        add_test(NAME system.live COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/integration/system_commands.py" "$<TARGET_FILE:blacksite>")
        set_tests_properties(system.live PROPERTIES TIMEOUT 25)
    endif()
endif()

if(TARGET blacksite_terminal)
    add_executable(blacksite_terminal_checks unit/terminal_checks.cpp)
    target_link_libraries(blacksite_terminal_checks PRIVATE blacksite_terminal)
    add_test(NAME terminal.engine COMMAND blacksite_terminal_checks)
    set_tests_properties(terminal.engine PROPERTIES TIMEOUT 15)
    if(Python3_Interpreter_FOUND)
        add_test(NAME terminal.apps COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/integration/terminal_apps.py" "$<TARGET_FILE:blacksite>")
        set_tests_properties(terminal.apps PROPERTIES TIMEOUT 40)
    endif()
endif()

if(Python3_Interpreter_FOUND AND TARGET blacksite)
    if(BLACKSITE_GUI)
        add_test(NAME workstation.gui COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/integration/workstation_smoke.py" "$<TARGET_FILE:blacksite>" gui)
        set_tests_properties(workstation.gui PROPERTIES TIMEOUT 20
            ENVIRONMENT "SDL_VIDEODRIVER=offscreen")
        if(BLACKSITE_SANITIZERS)
            # The offscreen Mesa OpenGL driver retains allocations at shutdown.
            set_property(TEST workstation.gui PROPERTY ENVIRONMENT
                "SDL_VIDEODRIVER=dummy;SDL_RENDER_DRIVER=software;SDL_FRAMEBUFFER_ACCELERATION=0")
        endif()
    endif()
    if(BLACKSITE_TUI)
        add_test(NAME workstation.tui COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/integration/workstation_smoke.py" "$<TARGET_FILE:blacksite>" tui)
        set_tests_properties(workstation.tui PROPERTIES TIMEOUT 15)
    endif()
endif()
