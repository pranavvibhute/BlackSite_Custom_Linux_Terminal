"""Compare the CLI with Linux kernel sources and signal only a test child."""
import os
import re
import signal
import socket
import subprocess
import sys
import time
from pathlib import Path

shell = sys.argv[1]


def run(command, status=0):
    result = subprocess.run([shell, "-c", command], capture_output=True, text=True, timeout=8)
    assert result.returncode == status, (command, result.returncode, result.stderr)
    return result


def wait_state(pid, stopped):
    deadline = time.monotonic() + 3
    while time.monotonic() < deadline:
        stat = Path(f"/proc/{pid}/stat").read_text().rsplit(")", 1)[1].split()
        if (stat[0] == "T") == stopped:
            return
        time.sleep(0.02)
    raise AssertionError(f"Process {pid} did not reach stopped={stopped}")


identity = run("sysinfo").stdout
assert f"Hostname: {os.uname().nodename}\n" in identity
assert f"Architecture: {os.uname().machine}\n" in identity
assert f"Kernel: {os.uname().release}\n" in identity

stats = run("telemetry 2 20").stdout
mem_total = int(next(line.split()[1] for line in Path("/proc/meminfo").read_text().splitlines()
                     if line.startswith("MemTotal:"))) * 1024
assert len(re.findall(r"^RAM: \d+ / " + str(mem_total) + " bytes used", stats, re.M)) == 2
filesystem = os.statvfs(".")
assert f"/ {filesystem.f_blocks * filesystem.f_frsize} bytes used" in stats
assert re.search(r"^CPU cpu: (\d+\.\d+%|N/A)$", stats, re.M)
assert "Network receive/send lo: " in stats

with subprocess.Popen(["/bin/sleep", "30"]) as child:
    try:
        row = run(f"proc info {child.pid}").stdout.splitlines()[1].split()
        assert row[:2] == [str(child.pid), str(os.getpid())], row
        assert row[3] == str(os.geteuid()), row
        assert re.search(rf"^\s*{child.pid} sleep \[", run("proc tree").stdout, re.M)
        assert str(child.pid) in run("proc list --match /bin/sleep --sort rss").stdout
        run(f"proc stop {child.pid}")
        wait_state(child.pid, stopped=True)
        run(f"proc resume {child.pid}")
        wait_state(child.pid, stopped=False)
        run(f"proc term {child.pid}")
        assert child.wait(timeout=3) == -signal.SIGTERM
    finally:
        if child.poll() is None:
            child.kill()

profile = run("profile /bin/sh -c 'printf payload; exit 7'", status=7)
assert profile.stdout == "payload"
assert all(text in profile.stderr for text in ("Wall time:", "User CPU:", "System CPU:", "Peak RSS:", "Exit status: 7"))
terminated = run("profile /bin/sh -c 'kill -TERM $$'", status=143)
assert "Terminating signal: 15" in terminated.stderr

interfaces = run("net interfaces").stdout
assert re.search(r"^\d+: lo UP LOOPBACK", interfaces, re.M)
assert "127.0.0.1/8" in interfaces
assert "127.0.0.1" in run("net dns localhost").stdout.splitlines()
with socket.socket() as listener:
    listener.bind(("127.0.0.1", 0))
    listener.listen()
    port = listener.getsockname()[1]
    assert re.search(rf"^TCP 127\.0\.0\.1:{port} \*:\* LISTEN\b", run("net connections").stdout, re.M)

    owners = run("net connections --listen --owners").stdout
    entry = next(line for line in owners.splitlines() if line.startswith(f"TCP 127.0.0.1:{port} "))
    assert str(os.getpid()) in entry.split()[-1].split(",")
    assert f"Connected to 127.0.0.1 port {port}" in run(f"net connect 127.0.0.1 {port}").stdout
    listener.settimeout(1)
    with listener.accept()[0]:
        pass

routes = run("net routes").stdout
assert re.search(r"^127\.0\.0\.1/32 - lo ", routes, re.M), routes
assert run("net discover lo").stdout.startswith("INTERFACE ADDRESS MAC STATE\n")
assert re.search(r"^1 lo [0-9.]+ [0-9.]+$", run("net watch 1 20").stdout, re.M)
