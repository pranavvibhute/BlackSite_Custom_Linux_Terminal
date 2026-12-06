cmake_minimum_required(VERSION 3.25)
project(blacksite VERSION 0.5.0 LANGUAGES CXX)

include(CTest)
option(BLACKSITE_PORTABLE_CHECKS "Build only host-independent learning and test targets" OFF)
option(BLACKSITE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(BLACKSITE_GUI "Build the SDL3/OpenGL graphical workstation" OFF)
option(BLACKSITE_TUI "Build the FTXUI system dashboard" OFF)
option(BLACKSITE_TERMINAL "Build the Linux PTY and libvterm terminal engine" ON)
option(BLACKSITE_EXPERIMENTS "Build Phase 0 learning experiments" ON)
option(BLACKSITE_GOOGLETEST "Build extended unit tests with system GoogleTest" OFF)

if(NOT BLACKSITE_PORTABLE_CHECKS)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64)$")
        message(FATAL_ERROR "BLACKSITE requires Linux x86-64. For host-independent checks use BLACKSITE_PORTABLE_CHECKS.")
    endif()
endif()

add_library(blacksite_options INTERFACE)
target_compile_features(blacksite_options INTERFACE cxx_std_23)
set(CMAKE_CXX_EXTENSIONS OFF)
target_compile_options(blacksite_options INTERFACE
    $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall;-Wextra;-Wpedantic;-Wconversion;-Wshadow>
    $<$<CXX_COMPILER_ID:MSVC>:/W4;/permissive->
)

if(BLACKSITE_SANITIZERS)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang)$")
        message(FATAL_ERROR "The sanitizer preset requires GCC or Clang on Linux.")
    endif()
    target_compile_options(blacksite_options INTERFACE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(blacksite_options INTERFACE -fsanitize=address,undefined)
endif()

if(NOT BLACKSITE_PORTABLE_CHECKS)
    add_library(blacksite_resources src/core/resources/unique_fd.cpp)
    target_include_directories(blacksite_resources PUBLIC include)
    target_link_libraries(blacksite_resources PUBLIC blacksite_options)
endif()

add_library(blacksite_shell_syntax src/shell/lexer.cpp src/shell/parser.cpp)
target_include_directories(blacksite_shell_syntax PUBLIC include)
target_link_libraries(blacksite_shell_syntax PUBLIC blacksite_options)

if(NOT BLACKSITE_PORTABLE_CHECKS)
    find_package(Threads REQUIRED)
    add_library(blacksite_system src/system/telemetry.cpp src/system/process.cpp)
    target_link_libraries(blacksite_system PUBLIC blacksite_resources Threads::Threads)

    add_executable(blacksite
        src/main.cpp
        src/ui/cli/cli.cpp
        src/ui/cli/line_editor.cpp
        src/shell/shell.cpp
        src/shell/executor.cpp
        src/shell/builtins.cpp
        src/shell/system_commands.cpp
    )
    target_link_libraries(blacksite PRIVATE blacksite_shell_syntax blacksite_resources blacksite_system)
    target_compile_definitions(blacksite PRIVATE BLACKSITE_VERSION="${PROJECT_VERSION}")
    if(BLACKSITE_TERMINAL)
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(VTERM REQUIRED IMPORTED_TARGET vterm>=0.3)
        add_library(blacksite_terminal src/terminal/pty.cpp src/terminal/ansi_parser.cpp src/terminal/screen.cpp)
        target_link_libraries(blacksite_terminal PUBLIC blacksite_resources PRIVATE PkgConfig::VTERM)
        target_sources(blacksite PRIVATE src/ui/cli/terminal_cli.cpp)
        target_link_libraries(blacksite PRIVATE blacksite_terminal)
        target_compile_definitions(blacksite PRIVATE BLACKSITE_HAS_TERMINAL)
    endif()
    if(BLACKSITE_GUI)
        if(NOT TARGET blacksite_terminal)
            message(FATAL_ERROR "BLACKSITE_GUI requires BLACKSITE_TERMINAL")
        endif()
        find_package(SDL3 3.2 CONFIG REQUIRED)
        find_package(OpenGL REQUIRED)
        find_package(Freetype REQUIRED)
        target_sources(blacksite PRIVATE src/ui/workstation/workstation.cpp src/ui/workstation/canvas.cpp
            src/ui/workstation/dashboard.cpp src/ui/workstation/pane.cpp)
        target_link_libraries(blacksite PRIVATE SDL3::SDL3 OpenGL::GL Freetype::Freetype)
        target_compile_definitions(blacksite PRIVATE BLACKSITE_HAS_GUI)
    endif()
    if(BLACKSITE_TUI)
        find_package(ftxui 6 CONFIG REQUIRED)
        target_sources(blacksite PRIVATE src/ui/tui/dashboard.cpp)
        target_link_libraries(blacksite PRIVATE ftxui::component ftxui::dom)
        target_compile_definitions(blacksite PRIVATE BLACKSITE_HAS_TUI)
    endif()
    install(TARGETS blacksite RUNTIME DESTINATION bin)
endif()

if(BLACKSITE_EXPERIMENTS)
    add_subdirectory(experiments/phase0)
endif()

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
