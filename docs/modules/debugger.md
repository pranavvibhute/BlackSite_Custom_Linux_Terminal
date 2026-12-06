# Native debugger

`debug PROGRAM [ARGS...]` starts a Linux x86-64 program under ptrace and stops at exec. `debug --attach PID` attaches to a separately launched process when the kernel permits it. Type `help` at the debugger prompt.

| Command | Result |
| --- | --- |
| `regs` | Show the general registers, flags, instruction pointer and stack pointer. |
| `maps` | List the virtual memory ranges, permissions, offsets and backing names reported by the kernel. |
| `memory ADDRESS [BYTES]` | Read up to 4096 bytes from the stopped target. Addresses can be decimal or hexadecimal with a `0x` prefix. |
| `disasm [ADDRESS [COUNT]]` | Decode instructions with Capstone, starting at RIP by default. |
| `break ADDRESS`, `delete ADDRESS`, `breakpoints` | Manage software breakpoints in an executable mapping of a debugger-launched target. |
| `step`, `continue` | Resume for one instruction or continue until the next stop. Ctrl+C pauses a running target in an interactive terminal. |
| `events` | Show recent stops and debugger actions. |
| `detach`, `quit` | Detach and release the target, or exit the debugger. Quitting an attached session detaches. Quitting a session that still owns its launched target ends that target. |

`trace PROGRAM [ARGS...]` reports syscall entry, raw argument registers, and return values on stderr. The program uses its own stdout. The trace follows the initial task and returns its exit or signal status. Numeric syscall identifiers remain visible when there is no built-in name.

## Process ownership and scope

The engine uses `PTRACE_TRACEME` for launches and `PTRACE_SEIZE` for attachment. It waits for ptrace stops before reading state. For an owned target, a breakpoint changes one instruction byte to INT3, restores it on a matching stop, and steps over the original instruction before rearming the breakpoint. Normal detach restores armed breakpoints first. [Linux ptrace manual](https://www.linuxman7.org/linux/man-pages/man2/ptrace.2.html)

The debugger targets the native x86-64 ABI and follows one task. Use software breakpoints with single-threaded programs that do not fork; breakpoints are restricted to debugger-launched targets. Debugger commands do not change kernel attach policy. A denied attach is reported with the kernel error. Memory inspection is read-only except for the breakpoint byte managed in an owned process.

## Workstation

Select an executable in the filesystem tree, open Investigation, and press Ctrl+D. The Debug view hosts the same debugger console through a separate PTY. The current session's mappings, register output and breakpoint events are visible in that pane. Ctrl+W closes it.
