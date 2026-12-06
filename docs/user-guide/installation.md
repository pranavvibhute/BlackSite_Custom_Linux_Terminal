# Installation and verification

In a Kali Linux x86-64 terminal, install prerequisites if needed.

```sh
sudo apt install build-essential cmake ninja-build libgtest-dev binutils pkg-config libvterm-dev libpcap-dev libssl-dev libcapstone-dev libseccomp-dev python3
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

The forensics module requires OpenSSL 3 development headers and libcrypto. Configure with `-DBLACKSITE_FORENSICS=OFF` to build without the Phase 7 commands.

The native debugger requires Capstone development headers and library. Configure with `-DBLACKSITE_DEBUGGER=OFF` to build without it. The debugger integration test uses Python, binutils and Linux ptrace.

The sandbox module uses libseccomp development headers and kernel Landlock ABI 3 or newer. Configure with `-DBLACKSITE_SANDBOX=OFF` to omit it. Namespace and delegated cgroup support are checked at runtime.

The graphical workstation uses toml++ headers for TOML profiles. Install `libtomlplusplus-dev` or set `TOMLPLUSPLUS_INCLUDE_DIR` to the directory containing `toml++/toml.hpp`.

For the full graphical build, install development packages for SDL3 3.2 or later, OpenGL, FreeType and toml++. The workstation uses DejaVu fonts by default. The text dashboard requires FTXUI 6. CMake accepts dependency prefixes in `CMAKE_PREFIX_PATH`. See the [release guide](release.md) for the optimized build and archive.
