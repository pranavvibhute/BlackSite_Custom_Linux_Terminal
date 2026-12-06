# Extensibility

## Trusted native commands

Include `blacksite/plugin/abi.h`, export `blacksite_plugin_v1` with C linkage and build a shared object. The descriptor supplies the ABI version, descriptor size, command name, description and entry point. The entry point receives the arguments following the module path, with a null sentinel. Pass plugin-specific settings as those arguments. Return a shell status from 0 to 255.

```sh
blacksite --plugin list ./plugins
blacksite --plugin describe /absolute/path/to/plugin.so
blacksite --plugin run /absolute/path/to/plugin.so argument
```

Discovery lists shared-object candidates without loading them. Both `describe` and `run` load the selected module, including its initializers, with the invoking user's permissions. Use trusted modules for both operations.

## Record and replay terminal output

```sh
blacksite --session record ./review.session /bin/sh
blacksite --session replay ./review.session
```

Recording is opt-in, requires an interactive terminal and starts a fresh PTY. Omit the program to start BLACKSITE. The terminal shows a recording indicator. Exit the child to stop. Files are created with owner-only permissions and existing files are preserved. Recording captures PTY output, which can include echoed input or secrets printed by a program. Input with echo disabled stays out of the recording unless the program displays it. Replay exports a transcript to stdout and escapes raw control and non-ASCII bytes.

## Workstation profiles

The GUI loads `$XDG_CONFIG_HOME/blacksite/workstation.toml` or `~/.config/blacksite/workstation.toml` by default. Use `blacksite --gui --config FILE` to select a profile explicitly. The GUI reads the profile on every launch. Terminal processes and tab contents live for the current application session.

```toml
[ui]
theme = "amber"
font_size = 16
refresh_ms = 250
active_workspace = "review"

[shortcuts]
next_workspace = "F9"
investigation = "F10"

[[workspace]]
name = "review"
root = "cases"

[[workspace]]
name = "local"
root = "/tmp"
```

The available themes are `cyan` and `amber`. Configure up to five existing workspace roots. Relative paths resolve from the profile's directory. The selected workspace determines the initial PTY directory and filesystem panel. The function-key actions are `focus`, `terminal`, `investigation`, `debug`, `recon`, `next_workspace` and `fullscreen`. Assign a unique key to each action.
