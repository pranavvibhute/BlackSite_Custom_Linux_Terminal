# Shell user guide

Run `blacksite` for a prompt, `blacksite -c 'command'` for one command, or `blacksite script.bs` for a file with one simple command per line. When stdin is redirected and no argument is supplied, BLACKSITE reads commands from stdin. External programs inherit stdin and can consume the following input. A script file keeps the script source separate from child stdin.

A line consists of a command name and zero or more arguments separated by spaces or tabs. Quotes can join adjacent pieces within an argument. Single quotes preserve their contents. Double quotes preserve spaces and accept backslash escapes for double quote, backslash, dollar and backtick. Outside quotes, a backslash preserves the next byte. An unquoted hash at the start of a word begins a comment. Quoted empty arguments are allowed.

| Command | Behavior |
| --- | --- |
| `cd [directory]` | Changes the shell process directory, using `HOME` when no directory is supplied. |
| `pwd` | Displays the physical working directory. |
| `export NAME=VALUE` | Adds or replaces a variable in the environment inherited by children. |
| `unset NAME` | Removes a variable from that environment. |
| `help` | Lists current built-ins. |
| `exit [status]` | Exits with a status from 0 through 255, defaulting to the last command's status. |

External programs use the shell environment and PATH search. BLACKSITE reports `127` when a program or its interpreter cannot be found, `126` for other launch errors, and `128 + signal` for a child terminated by a signal. Syntax and built-in usage errors return `2`. Blank and comment-only lines preserve the previous status.

Use `$NAME` or `${NAME}` for environment variables and `$?` for the previous pipeline status. Expansion works in unquoted and double-quoted words. Single quotes and escaped dollars preserve the text. Each expanded word stays a single argument, and unset variables expand to empty strings. A leading unquoted `~` expands to `HOME`. Unquoted `*` and `?` match file names. An unmatched pattern stays literal, and a redirection that matches multiple paths fails. Backticks remain literal. External commands support foreground pipelines and file redirections using `|`, `<`, `>`, `>>`, `2>` and `2>>`. Pipeline status comes from the last stage. Built-ins support the same file redirections. Standalone built-ins run in the shell process. Each piped built-in runs in a separate process, so directory changes and exit requests apply only to that stage. `;` runs the next pipeline unconditionally. `&&` runs it after success, and `||` runs it after failure. Pipelines bind before these operators, and conditional chains evaluate left to right. Each physical line stands alone. A command like `strings` may resolve to an installed external tool before BLACKSITE gains an equivalent built-in.

## Jobs and interactive input

End a pipeline with `&` to run it in the background. BLACKSITE tracks the processes in each job and reports the job ID. Use `jobs` to list active jobs, `fg %1` to resume job 1 in the foreground, and `bg %1` to resume it in the background. Without an ID, `fg` and `bg` select the most recent job. Ctrl+Z stops the foreground job and Ctrl+C interrupts it. Terminal job control needs a controlling terminal. The job-management commands run on their own, and `&` applies to the preceding pipeline.

Tab completes command names at the start of a line and paths in arguments. Use Up and Down to browse history, or type a fragment and press Ctrl+R to recall a recent match. Ctrl+U clears the current input. History keeps the latest 500 commands in memory and loads recent entries from `~/.blacksite_history`. Set `BLACKSITE_HISTORY` to override the history path or set it to an empty string to disable history on disk. Aliases and full cursor editing are outside the current shell grammar.

## System intelligence

- `sysinfo` displays hostname, kernel, distribution, architecture, CPU model and logical CPU count.
- `telemetry [samples [interval-ms]]` displays aggregate and per-core CPU use, RAM, swap, the filesystem containing the working directory, disk and network rates, uptime, load and available thermal sensors. The default is one report after a 250 ms interval. Rates use successive kernel counters and elapsed monotonic time. Missing sensors and unusable deltas display `N/A`.
- `proc list [--match text] [--state S] [--sort pid|cpu|rss]` lists visible processes and their effective UID, lifetime-average CPU usage, memory, threads and age. A multithreaded process can exceed 100% CPU.
- `proc tree` shows PID relationships. `proc info PID` shows details for one process. `proc stop PID`, `proc resume PID` and `proc term PID` send SIGSTOP, SIGCONT and SIGTERM respectively using Linux pidfds and kernel permission checks.
- `profile program [arguments...]` runs a program and writes its wall time, user and system CPU time, peak resident memory and exit information to stderr. The program retains its own stdin and stdout. The shell returns its exit code, or 128 plus the terminating signal.

The readings describe the running Linux environment. Disk rates list individual kernel devices, which may include stacked devices. The filesystem capacity uses total blocks and blocks free to the filesystem, including reserved blocks.

## File investigation

Use `inspect`, `hex`, `strings`, `hash` and `entropy` to examine files. Use `elf` for ELF tables, `checksec` for mitigation evidence, or `report` to write a combined summary. See the [Digital forensics guide](../modules/forensics.md).

## Debugging

Run `debug PROGRAM [ARGS...]` to open the debugger at program exec, `debug --attach PID` to inspect a permitted target, or `trace PROGRAM [ARGS...]` to log system calls. See the [Native debugger guide](../modules/debugger.md).

## Restricted execution

Use `sandbox --capabilities` to inspect kernel support, then run `sandbox -- PROGRAM [ARGS...]` to apply the default filesystem, network and resource restrictions. See the [restricted execution guide](../modules/sandbox.md) for namespace and cgroup options.
