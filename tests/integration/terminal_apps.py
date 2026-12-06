"""Drive BLACKSITE's outer relay through a real host PTY."""
import errno
import fcntl
import os
import pty
import select
import shutil
import signal
import struct
import sys
import tempfile
import termios
import time
from pathlib import Path

blacksite = sys.argv[1]


class Terminal:
    def __init__(self, *arguments):
        self.pid, self.fd = pty.fork()
        if self.pid == 0:
            os.environ.update(TERM="xterm-256color", BLACKSITE_HISTORY="", INPUTRC="/dev/null")
            os.execv(blacksite, [blacksite, "--terminal", *arguments])
        self.pending = b""
        self.exited = False

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        if not self.exited:
            try:
                os.kill(self.pid, signal.SIGTERM)
                self.finish(128 + signal.SIGTERM)
            except (ProcessLookupError, AssertionError):
                try:
                    os.kill(self.pid, signal.SIGKILL)
                    os.waitpid(self.pid, 0)
                except (ProcessLookupError, ChildProcessError):
                    pass
        os.close(self.fd)

    def send(self, data):
        os.write(self.fd, data)

    def resize(self, rows, columns):
        fcntl.ioctl(self.fd, termios.TIOCSWINSZ, struct.pack("HHHH", rows, columns, 0, 0))

    def pump(self, timeout):
        if select.select([self.fd], [], [], timeout)[0]:
            try:
                self.pending += os.read(self.fd, 8192)
            except OSError as error:
                if error.errno != errno.EIO:
                    raise

    def expect(self, text):
        deadline = time.monotonic() + 5
        while text not in self.pending and time.monotonic() < deadline:
            self.pump(0.08)
        assert text in self.pending, (text, self.pending[-2000:])
        before, self.pending = self.pending.split(text, 1)
        return before

    def finish(self, expected=0):
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline:
            pid, status = os.waitpid(self.pid, os.WNOHANG)
            if pid:
                self.exited = True
                assert os.waitstatus_to_exitcode(status) == expected, (status, self.pending[-2000:])
                return
            self.pump(0.05)
        raise AssertionError(f"Terminal did not exit: {self.pending[-2000:]!r}")


with Terminal() as shell:
    shell.expect(b"blacksite$ ")
    shell.resize(35, 100)
    # Wait for the command itself to observe the new PTY size.
    for _ in range(10):
        shell.send(b"stty size\r")
        shell.expect(b"\r\n")
        if b"35 100" in shell.expect(b"blacksite$ "):
            break
        time.sleep(0.08)
    else:
        raise AssertionError("PTY resize did not reach the shell")
    shell.send(b"exit 7\r")
    shell.finish(7)

python = shutil.which("python3")
with Terminal(python, "-q", "-i") as repl:
    repl.expect(b">>> ")
    repl.send(b"print('pty-' + 'python-marker')\r")
    repl.expect(b"pty-python-marker")
    repl.send(b"\x04")
    repl.finish()

with tempfile.TemporaryDirectory() as directory:
    path = Path(directory) / "blacksite-editor-fixture.txt"
    path.write_text("blacksite-editor-marker\n")
    vim = shutil.which("vim")
    if vim:
        with Terminal(vim, "-Nu", "NONE", "-i", "NONE", "-n", str(path)) as editor:
            editor.expect(b"blacksite-editor-marker")
            editor.send(b"\x1b:q!\r")
            editor.finish()
    else:
        print("Skipped Vim: executable unavailable")
    nano = shutil.which("nano")
    if nano:
        with Terminal(nano, "--ignorercfiles", str(path)) as editor:
            editor.expect(b"blacksite-editor-marker")
            editor.send(b"\x18")
            editor.finish()
    else:
        print("Skipped Nano: executable unavailable")


gdb = shutil.which("gdb")
if gdb:
    with Terminal(gdb, "-nx", "-q") as debugger:
        debugger.expect(b"(gdb) ")
        debugger.send(b'printf "%s%s", "pty-", "gdb-marker"\r')
        debugger.expect(b"pty-gdb-marker")
        debugger.expect(b"(gdb) ")
        debugger.send(b"quit\r")
        debugger.finish()
else:
    print("Skipped GDB: executable unavailable")
