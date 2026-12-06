# BLACKSITE

**Execute. Inspect. Isolate. Control.**

BLACKSITE is a C++23 Linux shell and systems workstation. It combines a native prompt, terminal panes, live telemetry, local network inspection, read-only file analysis, debugging and restricted program execution.

![BLACKSITE Command Center running on WSLg with terminal, filesystem, and live telemetry panels](docs/screenshots/command-center.png)

## Version 1.0 scope

The shell supports pipelines, redirection, job control, persistent history and completion. Custom aliases are pending. Workstation profiles persist workspace roots, theme and keyboard preferences. Tabs and split panes last for the running session. Restoring terminal sessions and layouts after restart, and saving directory bookmarks, are pending.

Enable the GUI and TUI when configuring a full workstation build. The Linux archive uses system shared libraries. See the [release guide](docs/user-guide/release.md) for packaging, dependencies and a walkthrough.

## Build on Linux x86-64

Use a C++23 compiler with `std::expected` support, CMake 3.25 or newer and Ninja. The Linux compiler baseline is GCC 13 or newer. The default terminal build also requires pkg-config and libvterm 0.3 or newer.

```sh
cmake --preset debug
cmake --build --preset debug
ctest --preset debug
./build/debug/blacksite
```

See the [installation guide](docs/user-guide/installation.md) for Kali, GoogleTest, sanitizers and installation.

## Use the shell

```sh
./build/debug/blacksite -c 'printf "%s\n" "hello from BLACKSITE"'
./build/debug/blacksite ./example.bs
./build/debug/blacksite --terminal
./build/debug/blacksite --terminal vim
```

At the prompt, `help` lists built-ins. The [shell guide](docs/user-guide/shell.md) describes the grammar and exit statuses. Phase 2 adds pipelines, redirection, command lists, word expansion, job control, interactive history and completion. Phase 3 adds Linux telemetry, process inspection and control, and command profiling. Phase 4 adds a PTY host and a reusable libvterm terminal engine. Phase 5 adds an optional native Command Center and an FTXUI dashboard. Phase 6 adds Linux socket diagnostics and optional libpcap packet inspection. Phase 7 adds read-only file analysis, hashes, entropy, and ELF reporting. Phase 8 adds native Linux debugging and syscall tracing. Phase 9 adds restricted execution with Landlock, seccomp, namespaces, and delegated cgroup limits.

## Study the code

- [Architecture](docs/architecture/overview.md)
- [Restricted execution](docs/modules/sandbox.md)
- [Native debugger](docs/modules/debugger.md)
- [Digital forensics](docs/modules/forensics.md)
- [Networking and Recon](docs/modules/network.md)
- [Native workstation and TUI](docs/user-guide/workstation.md)
- [Terminal engine](docs/modules/terminal.md)
- [System intelligence](docs/modules/system-intelligence.md)
- [Learning path](docs/LEARNING_PATH.md)
- [Implementation plan](docs/PLAN.md)
- [Command Center design reference](docs/design/command-center.md)
- [Development log](docs/development-log/initial-milestones.md)
- [Contributing](CONTRIBUTING.md)

[MIT license](LICENSE)

[Extensibility guide](docs/modules/extensibility.md) covers trusted plugins, session transcripts and workstation profiles. See the [release guide](docs/user-guide/release.md) for the Linux archive and a walkthrough.
