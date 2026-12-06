"""Check policy using disposable, local fixture processes and files."""
import os
import select
from pathlib import Path
import signal
import shutil
import socket
import subprocess
import sys
import tempfile
import time

binary, fixture = sys.argv[1:]


def invoke(command, **kwargs):
    return subprocess.run([binary, "-c", command], capture_output=True, text=True, timeout=12, **kwargs)


def run(arguments, expected=0):
    command = f"sandbox {arguments}"
    result = invoke(command)
    assert result.returncode == expected, (command, result.returncode, result.stdout, result.stderr)
    return result


caps = run("--capabilities").stdout
assert "Landlock ABI:" in caps and "Seccomp:" in caps and "Cgroup v2:" in caps
abi = int(caps.splitlines()[0].split()[2])
if abi < 3 or "Seccomp: unavailable" in caps:
    result = run(f"-- '{fixture}' code", 125)
    assert "setup failed" in result.stderr and "enforced Landlock" not in result.stderr
    print("SKIP: baseline enforcement is unavailable in this kernel context")
    sys.exit(77)

probe = run(f"--memory-mib 64 -- '{fixture}' probe")
assert "network, fork, memory and capabilities constrained" in probe.stdout
assert "enforced Landlock" in probe.stderr
assert "status 7" in run(f"'{fixture}' code", 7).stderr
assert "target exec failed" in run("-- /definitely-missing-blacksite-target", 127).stderr
assert "timed out" in run(f"--timeout-ms 180 -- '{fixture}' sleep", 124).stderr
run(f"--timeout-ms 4000 --cpu-seconds 1 -- '{fixture}' cpu", 128 + signal.SIGXCPU)
assert "missing delegated cgroup" in run(f"--processes 2 -- '{fixture}' code", 125).stderr

# The directly supervised target must stop even when the supervisor is killed.
with subprocess.Popen(
    [binary, "--builtin-stage", "0", "sandbox", "--timeout-ms", "10000",
     "--", "/bin/sh", "-c", 'echo "$$"; exec /bin/sleep 10'],
    stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
) as supervisor:
    try:
        assert select.select([supervisor.stdout], [], [], 5)[0], "sandbox target did not start"
        target = Path(f"/proc/{int(supervisor.stdout.readline())}/stat")
        supervisor.kill()
        supervisor.wait(timeout=5)
        for _ in range(100):
            try:
                if target.read_text().rsplit(")", 1)[1].split()[0] in {"Z", "X"}:
                    break
            except FileNotFoundError:
                break
            time.sleep(0.01)
        else:
            raise AssertionError("sandbox target survived its supervisor")
    finally:
        if supervisor.poll() is None:
            supervisor.kill()

with tempfile.TemporaryDirectory() as directory:
    root = Path(directory)
    permit = root / "allowed"
    permit.mkdir()
    allowed = permit / "written.txt"
    blocked = root / "blocked.txt"
    blocked.write_text("unchanged")
    run(f"'{fixture}' write '{blocked}'", 10)
    assert blocked.read_text() == "unchanged"
    run(f"'{fixture}' chmod '{blocked}'", 10)
    run(f"--write '{permit}' -- '{fixture}' write '{allowed}'")
    assert allowed.read_text() == "fixture\n"
    # A Windows-mounted checkout can reject Landlock allow rules for its executable.
    native = root / "sandbox-fixture"
    shutil.copy2(fixture, native)
    reads = f"--read /usr --read /lib --read /lib64 --read '{native}' --read '{permit}'"
    run(f"{reads} -- '{native}' read '{allowed}'")
    run(f"{reads} -- '{native}' read '{blocked}'", 10)
    assert "setup failed" in run(f"--read '{root / 'missing'}' -- '{fixture}' code", 125).stderr
    assert "not a cgroup v2" in run(f"--cgroup '{root}' -- '{fixture}' code", 125).stderr

invalid_stream, peer = socket.socketpair()
with invalid_stream, peer:
    result = invoke(f"sandbox '{fixture}' code", stdin=invalid_stream)
    assert result.returncode == 125 and "inherited standard stream is a socket" in result.stderr

if "cgroup namespaces: available" in caps:
    isolated = run(f"--isolate -- '{fixture}' namespace")
    values = dict(entry.split("=") for entry in isolated.stdout.split())
    assert values["pid"] == "1"
    for item, name in (("mount", "mnt"), ("network", "net"), ("pidns", "pid"), ("user", "user")):
        assert int(values[item]) != os.stat(f"/proc/self/ns/{name}").st_ino
    assert "private namespaces" in isolated.stderr
    assert "timed out" in run(f"--isolate --timeout-ms 400 -- '{fixture}' sleep", 124).stderr
else:
    namespaced = run(f"--isolate -- '{fixture}' namespace", 125)
    assert "setup failed" in namespaced.stderr and not namespaced.stdout
    print("Namespace creation unavailable here; verified fail-closed behavior")

if delegated := os.environ.get("BLACKSITE_TEST_CGROUP"):
    before = set(Path(delegated).glob("blacksite-*"))
    run(f"--cgroup '{delegated}' --memory-mib 64 --processes 2 -- '{fixture}' processes")
    stopped = run(f"--cgroup '{delegated}' --processes 2 --timeout-ms 750 -- '{fixture}' descendant", 124)
    child = Path(f"/proc/{int(stopped.stdout.strip())}/stat")
    try:
        assert child.read_text().rsplit(")", 1)[1].split()[0] in {"Z", "X"}
    except FileNotFoundError:
        pass
    assert set(Path(delegated).glob("blacksite-*")) == before
    print("Delegated cgroup enforced process and memory settings and cleaned up descendants")
else:
    print("Delegated cgroup enforcement needs BLACKSITE_TEST_CGROUP")
