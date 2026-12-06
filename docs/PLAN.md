# BLACKSITE implementation plan

Develop and validate each milestone in order. Keep the C++23 CLI independent of UI and advanced dependencies. Add targets and directories as their code arrives.

| Phase | Work | Validation gate |
| --- | --- | --- |
| 0 · Foundations | Build presets, strict diagnostics, CI, descriptor ownership, learning experiments | Debug and sanitizer CTest runs on Linux x86-64 |
| 1 · Custom shell | REPL, lexer, parser, simple-command AST, native built-ins, foreground execution | Grammar tests and real subprocess integration tests |
| 2 · Advanced shell | Expansion, pipelines, redirection, command lists, job control, history and completion | Process-status, descriptor-lifetime and interactive terminal tests |
| 3 · System intelligence | procfs/sysfs sampling, process tree, profiling and bounded telemetry history | Fixture tests plus comparison with live kernel data |
| 4 · Terminal | PTY sessions, educational ANSI parser, libvterm adapter and scrollback | PTY round trips, resize and interactive program checks |
| 5 · Workstation | SDL3/OpenGL/FreeType renderer, terminal panes, filesystem browser, telemetry, FTXUI TUI | Match the [Command Center reference](design/command-center.md) at its reference viewport and check live data, input and resizing on Linux |
| 6 · Networking | Local interfaces, socket and routing inspection, DNS, live counters, authorized capture and protocol parsing | Loopback and offline packet fixtures; identify privilege-dependent checks |
| 7 · Forensics | File signatures, hex, strings, EVP hashes, entropy, ELF and mitigation reports | Known hash vectors, malformed ELF fixtures and sanitizer runs |
| 8 · Debugging | ptrace state machine, registers, maps, breakpoints, stepping, Capstone and syscall tracing | Tests against a cooperating local debuggee; report unsupported capabilities |
| 9 · Sandbox | Namespaces, resource limits, cgroups v2, seccomp and audit results | Test enforcement and failures before claiming any restriction |
| 10 · Extensibility | Trusted plugin ABI, opt-in session recording and replay, workspace configuration | Plugin ABI checks, configuration round trips and recording behavior tests |
| 11 · Release | Integration, safety checks, benchmarks, docs and Linux packaging | Reproducible build, actual measurements and explicit authorization for publication |

## Dependencies

Use GCC 13 or newer as the initial Linux baseline, CMake 3.25 or newer, Ninja and CTest. Use a system GoogleTest package for unit tests when available. The default build has no download step. Record validated versions as each optional dependency lands.

Use libvterm in phase 4, SDL3, OpenGL, FreeType and FTXUI in phase 5, libpcap in phase 6, OpenSSL EVP in phase 7, Capstone in phase 8 and toml++ for TOML workspaces. Probe libraries at configuration time only when their modules are enabled. Probe kernel capabilities at runtime from the process that will use them.

## Environment and checklist

- [x] Inspect the local repository and existing files.
- [x] Probe WSL, the local compiler, build tools and Linux container access.
- [x] Establish module boundaries, phase gates and the dependency plan.
- [x] Add build/test presets and start the documentation.
- [ ] Verify Kali distribution, WSL2 status, x86-64 architecture and native tools.
- [ ] Check WSLg, procfs/sysfs, cgroups and isolation capabilities from Linux.
- [ ] Record native validation and update the development log at each phase.

The Windows workspace started with a local Git repository on `main`, with no commits or remotes. This session has Windows GCC 15.2.0, CMake 4.2.3 and Visual Studio's bundled Ninja. WSL returned `Wsl/E_ACCESSDENIED` and Docker's Linux engine pipe was unavailable. The Kali compiler, kernel architecture, display and capabilities require a Linux session to verify.

Prefer `~/projects/blacksite` on the WSL filesystem for Linux development. Telemetry collected in WSL describes the Linux guest. Sensors, packet capture, namespace support and cgroups delegation vary with the host and kernel. Show unavailable metrics explicitly and test isolation on native Linux as well.
