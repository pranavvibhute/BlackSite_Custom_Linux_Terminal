# Foundation experiments

Run the examples from `build/debug/experiments/phase0` after a Linux debug build.

## Compilation, linking and ELF

Build `arithmetic.cpp` and `link_main.cpp` separately with `g++ -std=c++23 -c`. Inspect the object files with `nm -C`: find the definition of `square(int)` and its unresolved use. Link both objects with `g++ link_main.o arithmetic.o -o link_demo` and run the resulting binary. Use `readelf -h -l link_demo` to inspect the ELF header and the loadable program segments. Try linking with the arithmetic object omitted and explain which build step fails.

## Virtual memory and ownership

Run `blacksite_experiment_memory` twice. The local object has automatic storage duration and the integer owned through `unique_ptr` has dynamic storage duration. The pointer values are addresses in the process's virtual address space. Observe them across runs and consider the role of address-space randomization.

Run `blacksite_experiment_mapping`. It asks `mmap` to create an anonymous read/write mapping and touches a byte before unmapping it. Set a debugger breakpoint at `munmap`, obtain the PID and locate the displayed address in that process's `/proc/<pid>/maps`. Explain how a mapping differs from a file descriptor and why code checks `MAP_FAILED`.

## Descriptors and process creation

Run `blacksite_experiment_process` and follow both ends of its pipe through `fork`. The child writes a small message and exits, while the parent drains the pipe and reaps the child. For a local exercise, move the parent's writer close after the read loop and observe the blocked read with a short `timeout`. Restore the close before the loop.

Run `blacksite_experiment_exec` to observe the successful `execve` path. In a local copy, change the path to an absent executable and observe the failure path. Explain which execution paths return to the original process image.
