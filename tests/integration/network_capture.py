"""Validate packet decoding and filtering without external traffic."""
import select
import socket
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

binary = sys.argv[1]


def run(command, status=0):
    result = subprocess.run([binary, "-c", command], capture_output=True, text=True, timeout=8)
    assert result.returncode == status, result.stderr
    return result


def ipv4(protocol, payload):
    return struct.pack("!BBHHHBBH4s4s", 0x45, 0, 20 + len(payload), 0, 0, 64, protocol, 0,
                       socket.inet_aton("127.0.0.1"), socket.inet_aton("127.0.0.2")) + payload


ethernet = b"\0" * 12
query = struct.pack("!6H", 123, 0x100, 1, 0, 0, 0) + b"\x09localhost\0\0\x01\0\x01"
udp = ipv4(17, struct.pack("!4H", 12345, 53, 8 + len(query), 0) + query)
tcp = ipv4(6, struct.pack("!HHIIBBHHH", 12345, 80, 0, 0, 0x50, 2, 0, 0, 0))
icmp = b"\x80\0\0\0\0\0\0\0"
extension = b"\x3a\0" + b"\0" * 6
ipv6 = struct.pack("!IHBB16s16s", 0x60000000, len(extension + icmp), 0, 64,
                   socket.inet_pton(socket.AF_INET6, "::1"), socket.inet_pton(socket.AF_INET6, "::2"))
frames = [ethernet + b"\x08\0" + udp, ethernet + b"\x08\0" + tcp,
          ethernet + b"\x86\xdd" + ipv6 + extension + icmp, b"\0" * 4]

with tempfile.TemporaryDirectory() as directory:
    fixture = Path(directory) / "packets.pcap"
    with fixture.open("wb") as capture:
        capture.write(struct.pack("<IHHIIII", 0xA1B2C3D4, 2, 4, 0, 0, 65535, 1))
        for frame in frames:
            capture.write(struct.pack("<IIII", 1, 0, len(frame), len(frame)) + frame)
    report = run(f"net read '{fixture}'").stdout
    assert "IPv4/UDP 127.0.0.1:12345 127.0.0.2:53" in report
    assert "DNS query id=123 name=localhost type=1" in report
    assert "IPv4/TCP 127.0.0.1:12345 127.0.0.2:80" in report and "SYN" in report
    assert "IPv6/ICMPv6 ::1 ::2" in report and "type=128 code=0" in report
    assert "truncated Ethernet header" in report
    filtered = run(f"net read '{fixture}' 20 'udp port 53'").stdout
    assert "DNS query" in filtered and "TCP" not in filtered and "ICMP" not in filtered
    assert run(f"net read '{fixture}' 1").stdout.count("\n") == 2
    assert "blacksite: net read:" in run(f"net read '{fixture}' 20 'invalid filter!'", 1).stderr

with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as listener:
    listener.bind(("127.0.0.1", 0))
    port = listener.getsockname()[1]
    with subprocess.Popen([binary, "-c", f"net capture lo 1 'udp dst port {port}'"],
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True) as capture:
        try:
            assert select.select([capture.stdout], [], [], 5)[0], "Capture did not initialize"
            header = capture.stdout.readline()
            if not header:
                _, errors = capture.communicate(timeout=3)
                assert capture.returncode == 1 and any(word in errors.lower() for word in
                    ("permission", "not permitted", "privilege")), errors
                print("Live packet capture unavailable to this unprivileged test session")
            else:
                assert header.startswith("NO PROTOCOL ")
                with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sender:
                    sender.sendto(b"blacksite test datagram", ("127.0.0.1", port))
                result, errors = capture.communicate(timeout=7)
                assert capture.returncode == 0 and f"127.0.0.1:{port}" in result, (result, errors)
        finally:
            if capture.poll() is None:
                capture.kill()
