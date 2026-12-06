"""Exercise foreground terminal handoff, job commands and the line editor."""
import os
import pty
import re
import select
import signal
import sys
from tempfile import TemporaryDirectory
import time

shell = sys.argv[1]
history_directory = TemporaryDirectory()
history = os.path.join(history_directory.name, "history")
with open(history, "w", opener=lambda path, flags: os.open(path, flags, 0o600)) as stream:
    stream.write("printf saved-marker\n")
pid, terminal = pty.fork()
if pid == 0:
    os.environ["BLACKSITE_HISTORY"] = history
    os.environ["PATH"] = "/usr/bin:/bin"
    os.execv(shell, [shell])

pending = b""


def expect(pattern):
    global pending
    deadline = time.monotonic() + 5
    while True:
        match = re.search(pattern, pending)
        if match:
            pending = pending[match.end():]
            return
        remaining = deadline - time.monotonic()
        if remaining <= 0 or not select.select([terminal], [], [], remaining)[0]:
            raise AssertionError(f"Missing {pattern!r} in {pending!r}")
        try:
            pending += os.read(terminal, 4096)
        except OSError as error:
            raise AssertionError(f"PTY closed while waiting for {pattern!r}: {pending!r}") from error


def send(data):
    os.write(terminal, data)


try:
    # A prompt alone precedes the first read, so wait for an echoed keystroke
    # to confirm the noncanonical editor is active.
    expect(rb"blacksite\$ ")
    send(b"saved-m\x12\n")
    expect(rb"\r\nsaved-markerblacksite\$ ")
    send(b"uns\t BLACKSITE_UNUSED; printf command-completed\n")
    expect(rb"\r\ncommand-completedblacksite\$ ")
    send(b"printf history-marker\n")
    expect(rb"\r\nhistory-markerblacksite\$ ")
    send(b"\x1b[A\n")
    expect(rb"\r\nhistory-markerblacksite\$ ")
    send(b"printf %s /proc/self/ex\t\n")
    expect(rb"\r\n/proc/self/exeblacksite\$ ")
    send(b"blacksite-missing-executable-for-test\n")
    expect(rb"blacksite: blacksite-missing-executable-for-test: [^\r\n]+\r\nblacksite\$ ")
    send(b"printf '%s' $?\n")
    expect(rb"\r\n127blacksite\$ ")
    send(b"cls\n")
    expect(rb"\x1b\[2J\x1b\[Hblacksite\$ ")

    # The marker is emitted only after the child owns the terminal.
    send(b"sh -c 'printf foreground-ready; exec sleep 30'\n")
    expect(rb"\r\nforeground-ready")
    send(b"\x1a")
    expect(rb"\[(\d+)\] \d+ Stopped\r\nblacksite\$ ")
    send(b"jobs\n")
    expect(rb"\r\n\[1\] \d+ Stopped\r\nblacksite\$ ")
    send(b"bg %1\n")
    expect(rb"\r\nblacksite\$ ")
    send(b"jobs\n")
    expect(rb"\r\n\[1\] \d+ Running\r\nblacksite\$ ")
    send(b"fg %1\n")
    deadline = time.monotonic() + 5
    while os.tcgetpgrp(terminal) == pid:
        if time.monotonic() >= deadline:
            raise AssertionError("fg did not hand the terminal to the job")
        time.sleep(0.01)
    send(b"\x03")
    expect(rb"blacksite\$ ")
    send(b"printf '%s' $?\n")
    expect(rb"\r\n130blacksite\$ ")
    send(b"profile /bin/sh -c 'printf profile-ready; exec sleep 30'\n")
    expect(rb"\r\nprofile-ready")
    send(b"\x03")
    expect(rb"Exit status: 130\r\nTerminating signal: 2\r\nblacksite\$ ")
    send(b"exit 0\n")
    _, status = os.waitpid(pid, 0)
    assert os.waitstatus_to_exitcode(status) == 0
    with open(history) as stream:
        assert "printf history-marker\n" in stream.readlines()
finally:
    try:
        group = os.tcgetpgrp(terminal)
        if group > 0:
            os.killpg(group, signal.SIGKILL)
    except OSError:
        pass
    try:
        os.kill(pid, signal.SIGKILL)
        os.waitpid(pid, 0)
    except (ProcessLookupError, ChildProcessError):
        pass
    os.close(terminal)
    history_directory.cleanup()
