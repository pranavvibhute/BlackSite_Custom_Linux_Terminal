"""Verify the optional native GUI and TUI through their normal launch paths."""
import errno
import fcntl
import os
from pathlib import Path
import pty
import select
import signal
import struct
import subprocess
import sys
import tempfile
import termios
import time

binary, mode = sys.argv[1:]


def gui():
    with tempfile.TemporaryDirectory() as temp:
        path = Path(temp) / "workstation.bmp"
        config = Path(temp) / "workstation.toml"
        profile = """[ui]
theme = "amber"
active_workspace = "review"
font_size = 17
refresh_ms = 350

[shortcuts]
next_workspace = "F9"

[[workspace]]
name = "review"
root = "."
"""
        config.write_text(profile)
        command = [binary, "--gui", "--config", str(config), "--snapshot", str(path)]
        subprocess.run(command, check=True, timeout=15)
        assert config.read_text() == profile
        pixels = path.read_bytes()
        assert pixels[:2] == b"BM"
        assert struct.unpack_from("<ii", pixels, 18) == (1672, 941)
        assert len(set(pixels[64:])) > 64, "The workstation screenshot is blank or missing its panels"
        config.write_text(profile.replace('next_workspace = "F9"', 'next_workspace = "F1"'))
        invalid = subprocess.run(command, capture_output=True, timeout=10)
        assert invalid.returncode == 1 and b"duplicate shortcut" in invalid.stderr, invalid


def tui():
    pid, terminal = pty.fork()
    if pid == 0:
        os.environ["TERM"] = "xterm-256color"
        os.execv(binary, [binary, "--tui"])
    status = None
    try:
        fcntl.ioctl(terminal, termios.TIOCSWINSZ, struct.pack("HHHH", 30, 100, 0, 0))
        buffer = bytearray()
        deadline = time.monotonic() + 7
        sent = False
        while time.monotonic() < deadline:
            if select.select([terminal], [], [], 0.05)[0]:
                try:
                    buffer.extend(os.read(terminal, 8192))
                except OSError as error:
                    if error.errno != errno.EIO:
                        raise
            if not sent and all(label in buffer for label in (b"BLACKSITE", b"PROCESSES BY RSS", b"RAM")):
                os.write(terminal, b"rq")
                sent = True
            child, result = os.waitpid(pid, os.WNOHANG)
            if child:
                status = os.waitstatus_to_exitcode(result)
                break
        assert sent and status == 0, (status, buffer[-1000:])
    finally:
        if status is None:
            try:
                os.kill(pid, signal.SIGKILL)
                os.waitpid(pid, 0)
            except (ProcessLookupError, ChildProcessError):
                pass
        os.close(terminal)


if mode == "gui":
    gui()
else:
    tui()
