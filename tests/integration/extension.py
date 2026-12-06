"""Check explicit plugin activation and opt-in PTY output capture."""
import errno
import os
from pathlib import Path
import pty
import stat
import subprocess
import sys
import tempfile

binary, good, bad, terminal_enabled = sys.argv[1:]


def cli(*args):
    return subprocess.run([binary, *args], text=True, capture_output=True, timeout=8)


listed = cli("--plugin", "list", str(Path(good).parent))
assert listed.returncode == 0 and good in listed.stdout and bad in listed.stdout, listed
describe = cli("--plugin", "describe", good)
assert describe.returncode == 0 and "A local test command" in describe.stdout, describe
command = cli("--plugin", "run", good, "argument with spaces")
assert command.returncode == 7 and command.stdout == "argument with spaces\n", command
wrong = cli("--plugin", "run", bad, "unused")
assert wrong.returncode == 1 and "incompatible" in wrong.stderr, wrong
assert cli("--plugin", "run", "./relative.so").returncode == 2

with tempfile.TemporaryDirectory() as root:
    path = Path(root) / "session"
    path.write_bytes(b"invalid")
    assert cli("--session", "replay", str(path)).returncode == 1
    path.unlink()

    def record():
        pid, fd = pty.fork()
        if pid == 0:
            os.execv(binary, [binary, "--session", "record", str(path), "/bin/sh", "-c",
                              "stty -echo; printf 'ready\\n'; read secret; printf '\\033[31mvisible\\n'; exit 7"])
        output = b""
        try:
            while True:
                try:
                    data = os.read(fd, 4096)
                except OSError as error:
                    if error.errno != errno.EIO:
                        raise
                    break
                if not data:
                    break
                if b"ready" not in output and b"ready" in output + data:
                    os.write(fd, b"hidden-input\n")
                output += data
        finally:
            os.close(fd)
        return os.waitstatus_to_exitcode(os.waitpid(pid, 0)[1]), output

    if terminal_enabled == "ON":
        status, output = record()
        assert status == 7 and b"recording terminal output" in output, (status, output)
        saved = path.read_bytes()
        assert b"hidden-input" not in saved and b"\x1b[31mvisible" in saved
        assert stat.S_IMODE(path.stat().st_mode) == 0o600
        replay = cli("--session", "replay", str(path))
        assert replay.returncode == 0 and r"\x1b[31mvisible" in replay.stdout, replay
        assert record()[0] == 1 and path.read_bytes() == saved
