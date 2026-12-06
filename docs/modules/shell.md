# Simple-command shell

```mermaid
flowchart LR
    Line[Input line] --> Lexer[Lexer]
    Lexer --> Parser[Parser]
    Parser --> Command[Command AST]
    Command --> Shell[Shell dispatch]
    Shell --> Builtin[Parent-process built-in]
    Shell --> Spawn[posix_spawnp]
    Spawn --> Wait[waitpid]
```

Read [the syntax API](../../include/blacksite/shell/syntax.hpp), [lexer](../../src/shell/lexer.cpp), [parser](../../src/shell/parser.cpp) and [syntax checks](../../tests/unit/syntax_checks.cpp) in that order. The lexer scans each input byte and gathers quoted or escaped text into owned strings. Tokens carry source byte offsets. The parser validates supported syntax, then builds an ordered argument vector. Syntax errors reach the user before dispatch. A blank line yields an empty optional command and leaves status unchanged.

Read [Shell::run_line](../../src/shell/shell.cpp) and [the built-ins](../../src/shell/builtins.cpp) next. The shell stores the last status and exit request. Parent-process built-ins update the current directory and environment that later children inherit. The CLI owns input and prompt handling. These objects are single-threaded since working directory and environment changes affect the whole process.

In [the executor](../../src/shell/executor.cpp), the argument strings own the memory behind `argv` until launch returns. `posix_spawnp` uses native PATH lookup and configures the child's interrupt signals without a C++ callback in a post-fork child. Its errors arrive as return values. The caller waits for the exact PID and retries an interrupted wait. Full process groups and terminal handoff are Phase 2 work. See [waitpid(2)](https://man7.org/linux/man-pages/man2/wait.2.html).

Build with the debug preset and run `ctest --preset debug -R shell`. Read the [user guide](../user-guide/shell.md) for the grammar and constraints.

**Exercises.** Predict the argument vector for `printf '%s\n' a" b" ''` and compare against the lexer. Then explain why `cd` could not change the shell directory if it ran in a child. Inspect the integer returned by a deliberately failing program and explain the difference between an exec failure and a launched program that exits with status 127.
