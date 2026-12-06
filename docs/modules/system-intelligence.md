# System intelligence

The telemetry and process APIs live under `include/blacksite/system`. The shell commands render their results independently of any terminal dashboard.

The collector reads Linux procfs and sysfs along with `statvfs` and `uname`. It stores cumulative CPU, disk and network counters alongside a monotonic timestamp. Divide counter differences by elapsed seconds for a rate. For CPU, subtract idle and I/O wait from the total delta before calculating the percentage. A counter reset or newly visible device has no usable rate for its first sample.

`TelemetryCollector` has a stop-aware worker and a bounded, mutex-protected history. Readers receive snapshot copies. The worker joins before its queue and synchronization objects are destroyed. The shell starts a collector for each telemetry invocation. Future UI consumers can own a longer-lived collector without changing the sampling code.

The process parser finds the closing parenthesis in `/proc/PID/stat` before reading numeric fields so a name containing spaces or parentheses cannot shift field positions. Inspection checks start time again after reading command line and ownership to reject a reused PID. Process actions open a pidfd and signal that descriptor so the target cannot change between opening the handle and sending the signal.

The profiler launches the requested executable with `posix_spawnp` and collects its accounting data using `wait4`. It uses a monotonic clock for elapsed time. When the profiler shares a foreground process group with its program, it can collect and report the program's Ctrl+C termination.

## Try it

1. Run `telemetry 3 1000` and compare memory with `/proc/meminfo` and uptime with `/proc/uptime`.
2. Start a disposable `sleep 30` in a second terminal. Use `proc tree` and `proc info PID` to locate it and compare the parent PID with `/proc/PID/status`.
3. Run `profile /bin/sleep 0.1` and compare elapsed time with CPU time.
