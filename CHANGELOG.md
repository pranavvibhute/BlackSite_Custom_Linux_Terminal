# Changelog

## 0.5.0 · Native workstation

- Added the SDL3/OpenGL Command Center, its Focus and Investigation views, and the FTXUI dashboard.
- Added independent workspace tabs, terminal splits, file navigation and a hex preview.
- Connected telemetry, processes and local sockets to live Linux data.
- Passed all 20 tests in both Kali presets and verified window interactions on WSLg.

## 0.4.0 · Terminal engine

- Added Linux PTY sessions, a libvterm screen and scrollback model, input encoding, and a separate educational ANSI parser.
- Added the `--terminal` launcher for BLACKSITE and other terminal applications.
- Passed all 18 tests in both Kali presets. The application test exercised BLACKSITE, Python, Vim, Nano and GDB.

## 0.3.0 · System intelligence

- Added system identity, sampled telemetry and bounded background collection.
- Added process inspection, filtering, tree output and pidfd-based process control.
- Added native command profiling with wall time, CPU time, peak RSS and exit information.
- Passed all 16 tests in both Kali presets.

## 0.2.0 · Advanced shell

- Added pipelines, file redirection, command lists, word expansion, job control and interactive history and completion.
- Passed all 14 tests in both Kali presets, including the controlling-terminal integration test.

## 0.1.0 · Unreleased

- Added the simple-command lexer and parser, Linux CLI, six built-ins and foreground execution.
- Added portable grammar checks and native shell integration scenarios.
- Passed all 13 debug tests on Kali WSL, including the native shell integration suite.

## 0.0.1 · Foundation

- Added CMake presets, CTest, Linux CI configuration and move-only descriptor ownership.
- Added compilation, memory, process and descriptor experiments.
- Recorded initial architecture decisions and the development roadmap.
