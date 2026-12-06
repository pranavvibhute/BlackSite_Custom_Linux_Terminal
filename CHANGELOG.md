# Changelog

## 1.0.0 · Linux release

- Added an optimized release preset and a Linux x86-64 archive with documentation and the public plugin header.
- Hardened sandbox target cleanup when the supervisor is killed and added integration coverage.
- Added a release walkthrough and a repeatable CLI benchmark.

## 0.10.0 · Extensibility

- Added discovery and explicit activation for trusted native modules with a versioned C ABI.
- Added opt-in PTY output recording and control-safe transcript replay.
- Added TOML workstation profiles with workspace roots, an initial workspace, themes and function-key shortcuts.

## 0.9.0 · Sandbox

- Added native sandbox execution with Landlock, seccomp, dropped capabilities, and CPU, memory, and wall-clock limits.
- Added optional Linux namespaces and delegated cgroup v2 controls with descendant cleanup.
- Added a Sandbox workstation tab and runtime capability reporting.
- Passed all 24 tests in both Kali presets, including delegated cgroups, and verified the Sandbox tab on WSLg.

## 0.8.0 · Native debugging

- Added x86-64 ptrace launch and permitted attachment, registers, memory and mapping inspection, breakpoints and single stepping.
- Added Capstone disassembly, syscall tracing, and a debugger console launched from Investigation.
- Passed all 23 tests in both Kali presets. Verified the native debugger console on WSLg.

## 0.7.0 · Digital forensics

- Added file signatures, hex and ASCII views, string extraction, OpenSSL EVP hashing and verification, and Shannon entropy.
- Added ELF header, segment, section, symbol and dependency inspection, along with mitigation and investigation reports.
- Reused the file reader and signature detection in Investigation view.
- Passed all 22 tests in both Kali presets, including malformed ELF and digest fixtures.

## 0.6.0 · Networking and Recon

- Added interface and socket inspection, DNS resolution, and TCP connectivity checks.
- Added route and passive neighbor discovery, socket owners, and network throughput sampling.
- Added optional libpcap live capture, BPF filtering, and offline metadata inspection.
- Passed both Kali test presets. The capture test decoded offline fixtures and verified the live-capture permission error.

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
