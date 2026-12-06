# Linux release guide

BLACKSITE 1.0.0 targets Linux x86-64. Start with the [build dependencies](installation.md). CMake 3.25 or newer and Ninja are required. The release preset builds an optimized executable without the learning experiments. Add `-DBLACKSITE_GUI=ON` for the graphical workstation or `-DBLACKSITE_TUI=ON` for the text dashboard.

## Build and package

```sh
cmake --preset release -DBLACKSITE_GOOGLETEST=ON -DBLACKSITE_GUI=ON -DBLACKSITE_TUI=ON
cmake --build --preset release
ctest --preset release --no-tests=error
SOURCE_DATE_EPOCH=1796541607 cpack --preset release
```

The archive is written under `build/release/packages/`. On WSL, package on a native Linux filesystem. From a Windows-mounted checkout, use `cpack --preset release -B /tmp/blacksite-packages` with the same `SOURCE_DATE_EPOCH` so the archive receives normal Linux file permissions. It contains the executable, documentation, license and the public C plugin header. Install to a user prefix with `cmake --install build/release --prefix "$HOME/.local"` or unpack the archive into a directory of your choice.

The archive uses system shared libraries. Match the build's x86-64 Linux runtime and check unresolved libraries with `ldd path/to/bin/blacksite`. A build with all modules enabled needs libvterm, libpcap, OpenSSL libcrypto, Capstone, libseccomp, SDL3, FreeType and the standard C/C++ runtime. The GUI also needs a working display backend and DejaVu fonts. Features requiring kernel access can vary independently of the package.

## Local demonstration

Use the installed executable or replace `blacksite` with `./build/release/blacksite`.

```sh
blacksite -c 'printf "%s\n" "BLACKSITE" | cat'
blacksite -c 'telemetry; net interfaces; net dns localhost'
blacksite -c 'inspect /bin/ls'
blacksite -c 'sandbox --capabilities'
blacksite -c 'sandbox -- /bin/echo restricted-run'
blacksite --gui
```

In the workstation, open Investigation with F3, Recon with F5, and Sandbox with Alt+5. The Sandbox tab reports available controls. The example target runs with the active policy and prints its audit result. For a terminal transcript, run `blacksite --session record demo.session /bin/echo recorded`, then `blacksite --session replay demo.session`.

Capture the workstation with `blacksite --gui --snapshot workstation.bmp`. The workstation shows host information, paths and live processes and sockets, so review the image before sharing it.

## Security boundaries

The normal shell runs commands with the caller's permissions. Use the [sandbox command](../modules/sandbox.md) to request restrictions and inspect its audit result. It is an educational mechanism. Keep sensitive host files out of workloads by supplying and verifying read allowlists. Kernel policy governs ptrace attachment and live packet capture. Use these features only with targets and traffic you are authorized to inspect.

Native plugins run with the caller's privileges once explicitly loaded. A listing does not load modules. Terminal recordings can retain secrets that a program echoes or displays. Replay escapes control sequences, and recording files start with owner-only permissions. See the [extensibility guide](../modules/extensibility.md) for details.

## Performance

Run `python3 tools/benchmark.py build/release/blacksite` from the checkout. These timings come from the extracted 1.0.0 executable on Kali WSL2 with GCC 15.2 and all modules built. Each command ran 25 times after three warmups. The measurements include process startup and represent this machine and workload.

| Command | Median | p95 |
| --- | ---: | ---: |
| Shell pipeline | 5.34 ms | 6.07 ms |
| Process snapshot | 5.02 ms | 5.88 ms |
| Interface snapshot | 7.44 ms | 10.80 ms |
| SHA-256 of 8 MiB | 13.68 ms | 16.00 ms |
| ELF report | 6.86 ms | 7.85 ms |
| Sandbox launch | 13.31 ms | 18.33 ms |
