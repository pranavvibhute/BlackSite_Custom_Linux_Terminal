# Restricted execution

`sandbox PROGRAM [ARGS...]` starts a program under Linux resource and access restrictions. Use `sandbox --capabilities` to see which kernel mechanisms this session can use. BLACKSITE reports setup, enforcement, timeout, and exit status on stderr. The program retains the caller's standard streams, except that socket-backed standard streams are rejected.

```text
sandbox --capabilities
sandbox -- /usr/bin/printf '%s\n' hello
sandbox --isolate --memory-mib 128 --cpu-seconds 1 --timeout-ms 2000 -- ./program
sandbox --write ./results -- ./trusted-tool
```

The default policy blocks IPv4, IPv6, Unix, and other socket creation, as well as process creation and signals sent by the target. It sets `no_new_privs`, drops effective, permitted, inheritable and ambient capabilities, disables core dumps, and enforces a 256 MiB virtual address-space limit, a two-second CPU limit and a five-second wall timeout. It drops the capability bounding set when the setup context can do so. Seccomp blocks selected kernel, process, filesystem metadata and device operations. CPU and address-space limits apply per task. [Linux seccomp userspace API](https://www.kernel.org/doc/html/latest/userspace-api/seccomp_filter.html)

## Filesystem rules

Landlock ABI 3 or newer enforces filesystem access. By default, the program can read and execute accessible files, and writes through supported filesystem operations are denied. Repeat `--write PATH` for specific writable files or directories. Supplying any `--read PATH` switches the policy to an explicit read and execute allow-list. A dynamically linked program also needs access to its interpreter and libraries. For example, a fixture on Kali's native filesystem can use repeated `--read` options for its executable, approved data, and the applicable library directories.

Requested paths and filesystem policy are checked before execution. On this WSL2 installation, the Linux filesystem supported explicit read allow-lists, while a rule targeting an executable in the Windows-mounted checkout caused its exec to be denied. Use a native Linux path for that workflow. Inherited standard output can still write to a destination opened by the caller before the sandbox starts. [Linux Landlock userspace API](https://www.kernel.org/doc/html/latest/userspace-api/landlock.html)

## Namespaces and cgroups

`--isolate` additionally creates user, mount, PID, network, IPC, hostname, and cgroup namespaces. It uses private mount propagation and mounts a read-only procfs for the new PID namespace. The host filesystem remains visible according to the Landlock policy. The network namespace begins with no configured network access, and the syscall policy still blocks sockets.

`--cgroup PATH` requires a cgroup v2 subtree already delegated to the calling user, with the `pids` and `memory` controllers enabled and a usable `cgroup.kill` control. BLACKSITE creates a private leaf, adds the waiting child before releasing the setup gate, sets `pids.max` and `memory.max`, and removes the leaf after stopping descendants. `--processes N` above one requires this option. When namespaces are enabled, the leaf reserves one additional task for the namespace supervisor. BLACKSITE does not change controllers in the supplied parent. [Linux cgroup v2 documentation](https://docs.kernel.org/admin-guide/cgroup-v2.html)

## Status and scope

A timeout returns 124. Setup or cleanup failure returns 125. Exec failure returns 126 or 127. Otherwise BLACKSITE returns the target's exit status or 128 plus the terminating signal. An unavailable requested control fails before the program runs. The capability report distinguishes mounted cgroup v2 from a usable delegated subtree.

This is an educational policy for running known programs with explicit restrictions. It inherits the caller's environment, and the default policy permits reads. Its constraints depend on the running kernel and filesystem. The workstation Sandbox view runs the capability probe and provides a terminal for invoking the same `sandbox` command. Commands in that terminal only receive the restrictions when launched through `sandbox`.
