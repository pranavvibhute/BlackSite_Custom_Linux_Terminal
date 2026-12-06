# 0003 · Spawn foreground commands using posix_spawnp

**Status** Accepted for Phase 1

The first shell milestone needs PATH search, inherited descriptors, an argument vector and exact child-status collection. Use `posix_spawnp` with spawn attributes for signal defaults and `waitpid` for status. Built-ins run in the shell process.

An explicit `fork` plus `execvp` pair offers direct control of the child setup and is demonstrated separately in the foundation material. Spawn attributes keep this single-command launch path small and avoid a post-fork section that uses the C++ runtime. Later pipeline and job-control work should revisit launch design when file actions, process groups and terminal ownership need to be coordinated.

The implementation follows Linux/glibc behavior for launch errors, uses the current environment and leaves descriptor inheritance unchanged. It has no shell-language fallback for executable text files without a recognized format or shebang.
