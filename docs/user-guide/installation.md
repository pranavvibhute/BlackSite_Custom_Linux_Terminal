# Installation and verification

In a Kali Linux x86-64 terminal, install prerequisites if needed.

```sh
sudo apt install build-essential cmake ninja-build libgtest-dev binutils pkg-config libvterm-dev python3
uname -sm
g++ --version
cmake --version
ninja --version
```

On Windows, run `wsl --list --verbose` in your normal Windows terminal to verify that Kali uses WSL2. Open the project in Kali and prefer a directory under `~/projects` for faster build I/O. See the [Kali package repository](https://http.kali.org/pool/main/g/googletest/) for GoogleTest package builds.

From the repository root in Linux, configure and check both presets.

```sh
cmake --preset debug -DBLACKSITE_GOOGLETEST=ON &&
  cmake --build --preset debug &&
  ctest --preset debug --no-tests=error

cmake --preset sanitized -DBLACKSITE_GOOGLETEST=ON &&
  cmake --build --preset sanitized &&
  UBSAN_OPTIONS=halt_on_error=1 ctest --preset sanitized --no-tests=error

cmake --install build/debug --prefix "$HOME/.local"
```

If CMake couldn't find Ninja or a compiler, install the prerequisites inside Kali and rerun configuration with `cmake --fresh --preset debug -DBLACKSITE_GOOGLETEST=ON`. This resets the failed debug configuration before CMake looks for the tools again.

The optional `portable-checks` preset builds the grammar and portable experiments on a supported host compiler. It excludes Linux executables and checks.

The terminal engine requires libvterm 0.3 or newer. Configure with `-DBLACKSITE_TERMINAL=OFF` for a shell-only build. The terminal application tests use Python and exercise Vim, Nano and GDB when those applications are installed.
