# BLACKSITE

**Execute. Inspect. Isolate. Control.**

BLACKSITE is a native C++23 Linux shell and the foundation of a systems workstation. The current source implements a standalone prompt, a simple-command grammar with quoting, built-ins, foreground program execution and line-by-line scripts. The Phase 1 baseline passed all 13 debug and sanitizer tests on Kali WSL.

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

At the prompt, `help` lists built-ins. The [shell guide](docs/user-guide/shell.md) describes the grammar and exit statuses. Phase 2 adds pipelines, redirection, command lists, word expansion, job control, interactive history and completion. Phase 3 adds Linux telemetry, process inspection and control, and command profiling. Phase 4 adds a PTY host and a reusable libvterm terminal engine. Phase 5 adds an optional native Command Center and an FTXUI dashboard.

## Study the code

- [Architecture](docs/architecture/overview.md)
- [Native workstation and TUI](docs/user-guide/workstation.md)
- [Terminal engine](docs/modules/terminal.md)
- [System intelligence](docs/modules/system-intelligence.md)
- [Learning path](docs/LEARNING_PATH.md)
- [Implementation plan](docs/PLAN.md)
- [Command Center design reference](docs/design/command-center.md)
- [Development log](docs/development-log/initial-milestones.md)
- [Contributing](CONTRIBUTING.md)

[MIT license](LICENSE)
