"""Exercise ptrace only on owned fixtures and an expressly consenting child."""
import errno
import os
import pty
import re
import select
import signal
import subprocess
import sys
import time

binary, fixture = sys.argv[1:]


def shell(command, commands="", timeout=12):
    return subprocess.run([binary, "-c", command], input=commands, text=True, capture_output=True, timeout=timeout)


def skipped(text):
    return "Operation not permitted" in text or "Permission denied" in text


addresses = {}
for line in subprocess.check_output(["nm", "--defined-only", fixture], text=True).splitlines():
    fields = line.split()
    if len(fields) == 3 and fields[2] in ("blacksite_debug_point", "blacksite_debug_message"):
        addresses[fields[2]] = int(fields[0], 16)
point = addresses["blacksite_debug_point"]
message = addresses["blacksite_debug_message"]

run = shell(f"debug '{fixture}'", f"""regs
maps
memory {message:#x} 9
disasm {point:#x} 3
break {point:#x}
continue
regs
step
continue
events
delete {point:#x}
continue
""")
if skipped(run.stderr):
    print("SKIP: kernel policy blocks debugger launch")
    sys.exit(77)
assert run.returncode == 7, (run.stdout, run.stderr)
assert "Stopped after exec" in run.stdout and "RSP 0x" in run.stdout
assert fixture in run.stdout and "r-xp" in run.stdout
assert "42 4c 41 43 4b 53 49 54 45" in run.stdout
assert re.search(rf"^debug> {point:#x}  \w+", run.stdout, re.M), run.stdout
assert f"RIP {point:#x}" in run.stdout
# The event history also repeats the two independently hit breakpoints.
assert run.stdout.count(f"Breakpoint at {point:#x}") == 4, run.stdout
assert "Single-step stop" in run.stdout and "BLACKSITE_FIXTURE" in run.stdout

run = shell(f"trace '{fixture}'")
assert run.returncode == 7 and run.stdout == "BLACKSITE_FIXTURE\n", (run.stdout, run.stderr)
assert "enter getpid (" in run.stderr and "leave getpid = " in run.stderr
assert "Exited with status 7" in run.stderr
terminated = shell("trace /bin/sh -c 'kill -TERM $$'")
assert terminated.returncode == 143 and "Terminated by signal 15" in terminated.stderr
released = shell(f"debug '{fixture}'", f"break {point:#x}\ndetach\n")
assert released.returncode == 0 and "Detached" in released.stdout and "BLACKSITE_FIXTURE" in released.stdout
assert shell("debug /definitely-missing-blacksite-program").returncode == 127

with subprocess.Popen([fixture, "attach"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True) as target:
    try:
        read_end, write_end = os.pipe()
        try:
            wrapper = ("import os,sys; os.read(int(sys.argv[1]),1); "
                       "os.execv(sys.argv[2], [sys.argv[2], '--debug-session', '--attach', sys.argv[3]])")
            with subprocess.Popen([sys.executable, "-c", wrapper, str(read_end), binary, str(target.pid)],
                                  pass_fds=(read_end,), stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=subprocess.PIPE, text=True) as debugger:
                try:
                    target.stdin.write(f"{debugger.pid}\n")
                    target.stdin.flush()
                    assert select.select([target.stdout], [], [], 3)[0] and target.stdout.readline() == "Attach ready\n"
                    os.write(write_end, b"x")
                    output, error = debugger.communicate("regs\ndetach\n", timeout=8)
                    if skipped(error):
                        print("Permitted attach unavailable under this kernel configuration")
                    else:
                        assert debugger.returncode == 0 and "Paused" in output and "RIP 0x" in output, (output, error)
                        assert "Detached" in output
                finally:
                    if debugger.poll() is None:
                        debugger.kill()
        finally:
            os.close(read_end)
            os.close(write_end)
        target.stdin.write("x\n")
        target.stdin.flush()
        assert target.wait(timeout=3) == 0 and target.stdout.readline() == "Still running\n"
    finally:
        if target.poll() is None:
            target.kill()

pid, terminal = pty.fork()
if pid == 0:
    os.execv(binary, [binary, "--debug-session", fixture, "pause"])

pending = bytearray()


def expect(pattern):
    deadline = time.monotonic() + 5
    while True:
        match = re.search(pattern, pending)
        if match:
            del pending[:match.end()]
            return
        remaining = deadline - time.monotonic()
        assert remaining > 0 and select.select([terminal], [], [], remaining)[0], pending
        try:
            pending.extend(os.read(terminal, 8192))
        except OSError as error:
            if error.errno != errno.EIO:
                raise
            raise AssertionError(pending) from error


try:
    expect(rb"debug> ")
    os.write(terminal, b"continue\n")
    expect(rb"Pause fixture ready")
    os.write(terminal, b"\x03")
    expect(rb"Paused\r?\n")
    expect(rb"debug> ")
    os.write(terminal, b"regs\ncontinue\n")
    expect(rb"RIP 0x")
    expect(rb"Exited with status 0")
    _, status = os.waitpid(pid, 0)
    assert os.waitstatus_to_exitcode(status) == 0
finally:
    try:
        os.kill(pid, signal.SIGKILL)
        os.waitpid(pid, 0)
    except (ProcessLookupError, ChildProcessError):
        pass
    os.close(terminal)
