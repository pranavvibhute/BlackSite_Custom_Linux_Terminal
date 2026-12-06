# Architecture

```mermaid
flowchart TD
    CLI[CLI] --> Shell[Shell engine]
    GUI[Future TUI and graphical UI] --> Session[Future application and session layer]
    Session --> PTY[Future terminal and PTY engine]
    PTY --> CLI
    Session --> Engines[Future telemetry and analysis engines]
    Shell --> OS[POSIX and Linux interfaces]
    PTY --> OS
    Engines --> OS
```

The CLI owns the interaction loop. The shell library turns a line into tokens and a command, then dispatches it. Keep tokenization and parsing independent of terminal and process I/O so they can be tested as ordinary C++. Linux adapters own interactions with process and descriptor APIs.

The terminal engine will eventually run BLACKSITE as a process connected to a PTY. Input and output cross the PTY, while the shell retains ownership of command execution and its working directory. This boundary also lets the terminal host other programs.

Shared infrastructure starts with descriptor ownership. Introduce application event and session interfaces when multiple modules need them. Telemetry sampling should publish snapshots across threads. Shell execution and GUI worker lifetimes should stay in separate processes.
