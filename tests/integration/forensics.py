"""Validate file analysis, hashes and ordinary, sectionless and malformed ELF."""
import hashlib
import os
import re
import subprocess
import struct
import sys
import tempfile
from pathlib import Path

binary, executable = sys.argv[1:]


def run(command, status=0):
    result = subprocess.run([binary, "-c", command], capture_output=True, text=True, timeout=6)
    assert result.returncode == status, (command, result.returncode, result.stderr)
    return result


with tempfile.TemporaryDirectory() as directory:
    base = Path(directory)
    abc = base / "a b"
    abc.write_bytes(b"abc")
    hashes = run(f"hash '{abc}' all").stdout
    for algorithm in ("md5", "sha1", "sha256"):
        expected = hashlib.new(algorithm, b"abc").hexdigest()
        assert f"{algorithm} {expected}" in hashes
        assert "MATCH" in run(f"hash '{abc}' {algorithm} {expected.upper()}").stdout
    assert "MISMATCH" in run(f"hash '{abc}' md5 {'0' * 32}", 1).stdout
    assert "62 63" in run(f"hex '{abc}' 1 2").stdout
    assert "|bc|" in run(f"hex '{abc}' 0x1 0x2").stdout
    assert "offset exceeds" in run(f"hex '{abc}' 4", 1).stderr

    uniform = base / "uniform"
    uniform.write_bytes(bytes(range(256)) * 2)
    entropy = run(f"entropy '{uniform}' 256").stdout
    assert "Entropy: 8.0000" in entropy and "0x100 8.0000" in entropy
    empty = base / "empty"
    empty.touch()
    assert "Entropy: 0.0000" in run(f"entropy '{empty}'").stdout

    png = base / "image"
    png.write_bytes(b"\x89PNG\r\n\x1a\n")
    assert "Signature: PNG" in run(f"inspect '{png}'").stdout
    entries = base / "strings"
    entries.write_bytes(b"\0" * 65534 + b"cross-boundary\0last")
    assert run(f"strings '{entries}' 4 2").stdout.splitlines() == ["0xfffe cross-boundary", "0x1000d last"]

    fifo = base / "fifo"
    os.mkfifo(fifo)
    assert "regular file" in run(f"inspect '{fifo}'", 1).stderr

    summary = run(f"inspect '{executable}'").stdout
    assert "Signature: ELF" in summary and "Class: ELF64" in summary and "Architecture: x86-64" in summary
    assert "GNU_STACK" in run(f"elf '{executable}' segments").stdout
    assert ".dynsym" in run(f"elf '{executable}' sections").stdout
    assert re.search(r"\bputs\b", run(f"elf '{executable}' imports").stdout)
    assert "blacksite_elf_export" in run(f"elf '{executable}' exports").stdout
    deps = run(f"elf '{executable}' deps").stdout
    assert "libc.so" in deps
    security = run(f"checksec '{executable}'").stdout
    assert all(item in security for item in ("NX stack: Enabled", "PIE: Enabled", "RELRO: Full",
                                               "Stack canary: Symbol evidence"))
    report_path = base / "report.txt"
    run(f"report '{executable}' > '{report_path}'")
    report = report_path.read_text()
    assert hashlib.sha256(Path(executable).read_bytes()).hexdigest() in report
    assert "Shared dependencies" in report and "RELRO: Full" in report

    data = bytearray(Path(executable).read_bytes())
    original = data[:]
    # Keep program headers and remove section metadata from the ELF64 little-endian header.
    struct.pack_into("<Q", data, 40, 0)
    struct.pack_into("<HH", data, 60, 0, 0)
    sectionless = base / "sectionless"
    sectionless.write_bytes(data)
    assert run(f"elf '{sectionless}' deps").stdout == deps

    # A header-only 32-bit big-endian relocatable file.
    ident = b"\x7fELF\x01\x02\x01" + b"\0" * 9
    header = ident + struct.pack(">HHIIIIIHHHHHH", 1, 20, 1, 0, 0, 0, 0, 52, 0, 0, 0, 0, 0)
    foreign = base / "elf32be"
    foreign.write_bytes(header)
    text = run(f"elf '{foreign}'").stdout
    assert all(item in text for item in ("ELF32", "Endian: Big", "PowerPC"))

    for index, malformed in enumerate((original[:4], original[:38], original[:64], original[:400])):
        broken = base / f"broken{index}"
        broken.write_bytes(malformed)
        assert "blacksite:" in run(f"checksec '{broken}'", 1).stderr
    data = original
    struct.pack_into("<Q", data, 32, (1 << 64) - 1)
    broken = base / "overflow"
    broken.write_bytes(data)
    assert "header table" in run(f"elf '{broken}'", 1).stderr
