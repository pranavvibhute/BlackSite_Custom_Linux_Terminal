# Terminal engine

Run `blacksite --terminal` to start BLACKSITE on a new Linux pseudoterminal. Use `blacksite --terminal vim` or pass another executable and its arguments to host a different application. The launcher requires an interactive host terminal.

## PTY session

`PtySession` owns a nonblocking master descriptor and the child PID. It creates a new session with `posix_spawnp` and opens the slave as the child's controlling terminal. The child's standard streams share the slave. Input crosses the master to the slave, and output travels back through the master. `TIOCSWINSZ` updates the window geometry and lets Linux notify the foreground process group. The session reaps its child and interprets Linux PTY hangups as end-of-stream. A native frontend can own independent PTY sessions for separate views.

## Production screen

`Screen` feeds program output into libvterm. It exposes the visible cells, cursor, alternate screen and a bounded scrollback buffer. Cells expose Unicode text, width, RGB colors, default-color flags and attributes. The selection API extracts UTF-8 from the screen and scrollback. Keyboard, mouse and bracketed-paste methods generate bytes for the PTY. A native frontend can render these cells and send the generated input back to the session.

The CLI launcher relays the PTY byte stream to the existing terminal and keeps a libvterm screen model alongside it. The host terminal renders the stream, handles its own selection and clipboard, and sends its own protocol replies. Graphical selection controls, clipboard integration, session tabs and split panes belong to the workstation phase.

## Educational parser

`AnsiParser` demonstrates streaming escape-sequence parsing independently of libvterm. It recognizes ASCII text, line breaks, cursor addressing, erase-display and rendition sequences. It retains parser state across input chunks and bounds the number and size of parameters. Production rendering uses the complete libvterm screen model.

## Verification

The terminal engine tests check streamed ANSI and UTF-8, RGB and indexed colors, selection, scrollback and resize, alternate screen behavior, input generation, and PTY round trips. The application test starts BLACKSITE and an interactive Python interpreter through the relay. It also exercises installed Vim, Nano and GDB.
