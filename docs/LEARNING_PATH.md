# Learning path

Follow the phases in order. Start by building and running the [portable experiments](learning-notes/foundations.md) or the full Linux presets.

1. **Compilation and linking.** Read the two source files for the linking experiment. Use `nm` and `readelf` on the Linux build to inspect object files and executable headers.
2. **User space and virtual memory.** Run the stack/dynamic-memory example and then the Linux mapping experiment. Examine virtual addresses, permissions and page size.
3. **Ownership and file descriptors.** Read [descriptor ownership](modules/resources.md) and follow the two endpoints in the process experiment. Observe how a reader gets EOF.
4. **Process creation.** Compare `fork` in the pipe example, `execve` in the replacement experiment, and `posix_spawnp` in the [shell](modules/shell.md).
5. **Tokenization, parsing and the AST.** Start with the syntax tests, then trace byte offsets and argument boundaries through lexer, parser and dispatch.
6. **Pipes, redirection, signals and job control.** Study how descriptor duplication and terminal foreground groups work together in the Phase 2 shell.
7. **procfs, sysfs and synchronization.** Study counter sampling, monotonic rates and snapshot lifetime in Phase 3.
8. **PTYs, terminal emulation and graphics.** Follow input from the renderer through the PTY to the shell after Phases 4 and 5.
9. **Networking, binary analysis and debugging.** Progress from local socket metadata to ELF parsing and the ptrace state model in Phases 6 through 8.
10. **Isolation and dynamic linking.** Compare namespace, cgroup and seccomp enforcement, then study the trusted plugin ABI in Phases 9 and 10.

Use the [glossary](learning-notes/glossary.md) while reading source. The [development log](development-log/initial-milestones.md) records the validation status.
