# Native workstation

Enable the optional graphical workstation and FTXUI dashboard when configuring the project. The command-line shell and PTY launcher build independently of the graphical libraries.

On Kali, use the SDL3, OpenGL, FreeType and FTXUI development packages available for your distribution version. The default GUI font is system DejaVu Sans Mono. You can override the regular font with `BLACKSITE_FONT`.

```sh
sudo apt install libsdl3-dev libgl-dev libfreetype-dev libftxui-dev fonts-dejavu-core
cmake --preset debug -DBLACKSITE_GUI=ON -DBLACKSITE_TUI=ON
cmake --build --preset debug
./build/debug/blacksite --gui
./build/debug/blacksite --tui
```

The graphical build requires SDL 3.2 or newer and an OpenGL-capable display. Under WSLg, use `SDL_VIDEODRIVER=x11` if the default video driver cannot initialize the OpenGL renderer. If a binary dependency requires a newer glibc than the active system provides, use a package from the same distribution release or build that dependency locally and set its CMake package path.

## Command Center

- **F1 / F2 / F3** switch between Focus, Command Center and Investigation. F4 opens the process monitor, F5 opens the connection list, and F8 cycles workspaces. Click the header items or use Alt+1 through Alt+5 to navigate.
- **Ctrl+T / Ctrl+W** open and close a terminal tab. **Ctrl+Backslash** adds a split pane or closes the active pane in an existing split. Click a pane to direct input to it.
- **Ctrl+Shift+C / Ctrl+Shift+V** copy a terminal selection and paste. Scroll the terminal with the mouse wheel or Shift+Page Up and Shift+Page Down. Hold Shift when selecting in a terminal program that reports mouse events.
- **Ctrl+Plus / Ctrl+Minus** scale terminal text. F11 toggles fullscreen, and Ctrl+Q exits. The dashboard keeps the reference aspect ratio as the window resizes.
- Select a directory in the filesystem tree to expand it and set the starting directory for new terminals in that workspace. Double-click a file for metadata and a hex preview.
- The process list supports a name or PID filter. The connections panel reads the kernel's local TCP and UDP tables. Process actions remain available through the shell's `proc` commands.

The five workspaces keep separate tabs, directory selections and expanded folders while the application runs. The Sandbox view probes kernel support and hosts a terminal for invoking restricted programs with the `sandbox` command.

## Capture and validate

`./build/debug/blacksite --gui --snapshot command-center.bmp` captures the 1672 × 941 Command Center after the first samples arrive. The file includes information from the running host. The debug GUI smoke test uses SDL's offscreen OpenGL driver. The sanitized GUI test uses SDL's dummy video driver and software renderer so leak checking stays enabled without reporting allocations retained by the offscreen OpenGL driver. The TUI smoke test runs through a PTY. Use WSLg or an actual X11 or Wayland session to check window interactions.

See the [Command Center reference](../design/command-center.md).

With the debugger enabled, select an executable in Investigation and press Ctrl+D to start it in the Debug console. Enter `help` for commands such as `regs`, `maps` and `continue`. Ctrl+W closes the debugger session.

See [workstation profiles](../modules/extensibility.md#workstation-profiles) for persistent workspace roots, themes and function-key shortcuts.
