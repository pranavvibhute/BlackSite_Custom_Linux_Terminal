# Development log

## Phase 0 · Foundations

Added the top-level CMake build, Ninja presets, CTest, Linux CI, repository guides, decision records, the move-only descriptor resource and five experiments. The experiments cover object file linking, memory and ownership, anonymous mappings, process creation, a pipe and process image replacement.

Portable linking and memory checks passed on Windows with GCC 15.2.0 and CMake 4.2.3. On Kali WSL, the debug run passed all three GoogleTest descriptor checks and all five foundation experiments. Start with `experiments/phase0` and `src/core/resources/unique_fd.cpp`.

## Phase 1 · Custom shell

Added the CLI, portable lexer/parser and simple-command AST, the command dispatcher, built-ins and `posix_spawnp` foreground execution. The stdin mode reads one command at a time without prefetching input needed by a child. Explicit script files use a close-on-exec descriptor.

The Windows portable check build passed all six CTest cases with compiler warnings treated as errors. The cases cover two experiments and four shell grammar checks. A GCC syntax-only check also passed for the shell dispatcher and main translation units. The Kali WSL debug run passed all 13 CTest cases, including the native shell integration test for execution, status, scripts and inherited stdin.

Study `include/blacksite/shell/syntax.hpp`, `src/shell/lexer.cpp`, `src/shell/parser.cpp` and `src/shell/executor.cpp` to follow argument storage, system-call error handling and process reaping. The [installation guide](../user-guide/installation.md) contains native build and test commands.

## Outstanding checks

- [x] Build and run the Linux debug preset with GoogleTest enabled.
- [x] Build and run the Phase 1 Linux sanitizer preset with GoogleTest enabled.
- [ ] Manually exercise the interactive prompt and terminal interrupts.
- [ ] Validate Phases 0 and 1 on Linux before proceeding with dependent pipeline and job-control work.
- [ ] Implement Phases 2–11 following the [implementation plan](../PLAN.md).

WSL returned `Wsl/E_ACCESSDENIED` for both listing and executing distributions in this session. Docker's Linux engine was unreachable. The portable preset is available for incremental syntax checks.

Creating the first local commit is pending. Git could read repository state but could not create `.git/index.lock` under the session's permissions.

## Phase 2 · Foreground pipelines and file redirection

The Phase 1 sanitizer run passed 13/13. The user exercised help, pwd, Ctrl+C at an empty prompt and exit. Interrupting a running foreground child remains a separate manual check.

The lexer and parser now build ordered pipeline stages with per-command redirections. The executor allocates close-on-exec pipes, launches all stages before waiting, closes parent endpoints and collects each child. The last stage supplies the pipeline status. Built-ins currently run standalone.

All six portable cases passed after this change. The expanded Linux integration suite covers multiple stages, an early reader exit, file input, truncation, append and final-stage status. Rebuild the debug and sanitized presets in Kali to validate the new executor.

Standalone and piped built-ins now support file redirection. Piped built-ins re-execute BLACKSITE in a child process to isolate changes to the directory, environment and exit state. Command lists support semicolons and short-circuit evaluation. The parser validates the entire line before execution. The Kali debug and sanitizer suites each passed all 13 tests, including the expanded shell integration cases.

### Phase 2 verification

Phase 2 now includes quote-aware variable and status expansion, leading tilde expansion, pathname matching, command lists, and foreground and background pipelines. Interactive jobs use process groups and terminal handoff. The line editor provides persistent history, reverse lookup and completion. See the shell guide for the supported grammar and editor commands.

The Kali debug and address/undefined-behavior sanitizer presets each passed all 14 tests. The PTY integration test passed five additional consecutive debug runs. It covers command and pathname completion, history recall across sessions, terminal handoff, Ctrl+Z, jobs, bg, fg, Ctrl+C and interrupted-command status.

## Phase 3 · System intelligence

BLACKSITE 0.3.0 adds `sysinfo`, `telemetry`, `proc` and `profile`. The telemetry worker publishes copies of a bounded sample history. Process inspection tolerates disappearing processes, and process signals use pidfds. Profiling reports native child resource usage and signal status.

Both Kali presets passed all 16 tests. The system fixtures exercise kernel-format parsing, counter deltas and history bounds. Live checks compare identities and capacity with kernel data, inspect and signal a disposable child, and verify profiler status. The PTY test verifies that a profiled foreground command reports a Ctrl+C termination.

## Phase 4 · Terminal engine

BLACKSITE 0.4.0 adds a move-only Linux PTY session, a libvterm screen with bounded scrollback and UTF-8 selection, and a separate instructional ANSI parser. The CLI relay hosts BLACKSITE or an external program and propagates window changes and child exit status.

The Kali debug and address/undefined-behavior sanitizer presets each passed all 18 tests using libvterm 0.3.3 from Kali packages extracted under /tmp. The terminal checks covered PTY ownership, input and output, resize, cursor and colors, wide Unicode characters, scrollback, paste and mouse encoding. The end-to-end test exercised BLACKSITE, Python, Vim, Nano and GDB. An SSH login and htop were outside this run. The graphical frontend remains Phase 5.

## Phase 5 · Native workstation

BLACKSITE 0.5.0 implements the supplied Command Center layout using SDL3/OpenGL and FreeType. The interface uses PTYs and libvterm for terminal panes, samples actual Linux telemetry, shows process and socket data and browses the local filesystem. Each workspace has independent tabs and directory state for the current application session. The optional FTXUI dashboard provides a lightweight alternative.

Compared the running 1672 × 941 capture with the reference. Verified terminal command entry, tabs, split panes, Focus, file preview, workspace switching, resizing to 1254 × 706 and terminal text scaling on WSLg. Captures are under the ignored build/phase5 directory.

Both Kali presets passed all 20 tests. The debug GUI smoke test uses offscreen OpenGL. Its sanitizer counterpart uses SDL's dummy video driver and software renderer with leak detection enabled because the local offscreen OpenGL stack retains allocations on shutdown. The shell-only build also compiled. Kali validation used SDL 3.2.28, FreeType 2.14.3 and FTXUI 6.1.9. SDL and FTXUI were built against the installed glibc because the available Kali binary packages required a newer glibc.

## Phase 6 · Networking and Recon

The first Phase 6 pass added `net interfaces`, `net connections` and `net dns HOSTNAME`. The shell and workstation share the socket-table reader. Integration verifies the loopback address, a temporary TCP listener and localhost resolution. Both Kali presets passed all 20 tests at this checkpoint, including the existing cls coverage.

BLACKSITE 0.6.0 adds route and neighbor inspection through rtnetlink, optional socket owner PIDs, per-interface throughput using the existing telemetry sampler, and TCP connectivity checks. Discovery reads the local neighbor cache without sending probes. The optional libpcap backend applies BPF filters and displays link, IP, transport and DNS metadata from live interfaces and saved captures.

Both Kali presets passed all 21 tests with the optional capture code built. Live socket tests covered loopback, localhost resolution, an ephemeral listener and its owner, routes, and throughput sampling. Capture fixtures covered IPv4 UDP/DNS, TCP, IPv6 with an extension header, ICMPv6, a truncated frame, output limits and BPF filters. The Kali account lacked live capture privileges. The test confirmed the permission error and exercised offline decoding without elevated capture privileges.

## Phase 7 · Digital forensics

BLACKSITE 0.7.0 adds read-only file inspection, hex and printable strings, OpenSSL EVP hashing and verification, Shannon entropy, and ELF investigation reports. The ELF reader validates file ranges, handles both classes and byte orders, and distinguishes mitigation indicators from symbol evidence. Investigation view uses the same file access and signature backend for its bounded preview.

Both Kali presets passed all 22 tests. The fixtures cover known digests, entropy and cross-block strings, an ELF with explicit mitigations and dynamic symbols, sectionless dependencies, an ELF32 big-endian header, malformed and truncated headers, and nonregular-file rejection. Compared /bin/ls shared-library entries with readelf. Verified the ELF signature and hex preview on WSLg and saved an image under the ignored build/phase7 directory. The local build used OpenSSL 3.0.20 from matching extracted packages.

## Phase 8 · Native debugging

BLACKSITE 0.8.0 adds a native x86-64 ptrace debugger, Capstone disassembly and syscall tracing. The debugger can launch an owned target or attach with kernel permission, inspect registers, mappings and memory, and single-step. Software breakpoints are scoped to owned single-threaded targets. Investigation launches a dedicated debugger PTY with Ctrl+D.

Both Kali presets passed all 23 tests. The debugger fixture verified exec stops, memory and register reads, disassembly, repeated breakpoint hits, step-over, byte restoration on detach, consenting attachment, syscall and signal status, and Ctrl+C pause followed by resume. The debugger test passed five consecutive debug runs after fixing a duplicate stop from terminal interrupt delivery. On WSLg, opened the fixture from Investigation and confirmed registers and disassembly in the Debug pane. The screenshot is under the ignored build/phase8 directory.

## Phase 9 · Sandbox

BLACKSITE 0.9.0 adds restricted program execution with Landlock, seccomp, capability dropping, resource limits and a wall-clock supervisor. The sandbox reports runtime support and setup failures. Optional namespace isolation adds a private process, mount and network view. Delegated cgroup v2 adds group-wide memory and task limits and cleanup of descendants. The workstation Sandbox tab displays available controls and accepts sandbox commands.

Both Kali presets passed all 24 tests inside a delegated systemd user scope. Integration exercised filesystem and socket restrictions, resource limits, namespace isolation, effective cgroup limits and descendant cleanup after timeout. On WSLg, opened the Sandbox tab and verified capability reporting and sandboxed command execution. The capture is under the ignored build/phase9 directory. For strict read allowlists, the integration fixture used the native Linux filesystem because Landlock rejected the executable allowlist on WSL's Windows-mounted project drive.

## Phase 10 · Extensibility

BLACKSITE 0.10.0 adds trusted native command modules through a versioned C ABI, explicit activation and directory discovery. Opt-in terminal recording writes PTY output to a new owner-only file. Replay exposes the transcript with control bytes escaped. TOML workstation profiles retain workspace roots, the initial selection, theme, function-key mappings, font size and telemetry refresh interval across launches.

WSLg verification opened a profile with the amber theme and a custom workspace root. The configured F9 shortcut switched to a second workspace and the PTY opened in its configured directory. Screenshots are under the ignored build/phase10 directory.

Both Kali presets passed all 25 tests. Integration verified discovery, explicit activation, ABI rejection, recording permissions, preservation of an existing recording, hidden input, and replay escaping. The GUI test loaded a TOML profile and rejected duplicate function-key mappings.

## Phase 11 · Linux release

BLACKSITE 1.0.0 adds an optimized release preset, a Linux x86-64 archive with the public plugin header and documentation, and a CLI benchmark. The sandbox target now binds its lifetime to its supervisor. Integration kills the supervisor directly and checks that the target exits. The release guide describes the sandbox, plugin, capture and recording boundaries.

Kali WSL2 passed 25 debug tests, 25 ASan/UBSan tests and 20 optimized release tests. The release sandbox also passed in a delegated systemd user cgroup. Cppcheck 2.21.0 reported aggregate initialization advisories, two pass-by-value advisories, and a missing-return warning on a path that calls _exit. Review found explicit initialization at the in-tree call sites and confirmed the debugger's failure paths terminate. The analyzer also reported initialization advisories in libpcap headers.

Built the optimized executable independently in two build directories. The executables matched byte for byte. On native Linux staging, CPack produced identical archives with a fixed SOURCE_DATE_EPOCH. The extracted executable passed pipeline, ELF inspection and sandbox smoke checks. WSLg captures show the Command Center and a successful restricted command. The release guide includes measured medians and p95 times for six CLI workloads.
