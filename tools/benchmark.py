"""Measure end-to-end release CLI latency on local, disposable inputs."""
import argparse
from pathlib import Path
import statistics
import subprocess
import tempfile
import time


def measure(binary, command, count):
    def once():
        started = time.perf_counter_ns()
        subprocess.run([binary, "-c", command], stdout=subprocess.DEVNULL,
                       stderr=subprocess.PIPE, check=True, timeout=10)
        return (time.perf_counter_ns() - started) / 1_000_000

    for _ in range(3):
        once()
    times = sorted(once() for _ in range(count))
    return statistics.median(times), statistics.quantiles(times, n=20, method="inclusive")[18]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=lambda path: str(Path(path).resolve(strict=True)))
    parser.add_argument("--samples", type=int, default=25)
    args = parser.parse_args()
    if args.samples < 2:
        parser.error("--samples must be at least 2")
    with tempfile.TemporaryDirectory(prefix="blacksite-bench-") as folder:
        sample = Path(folder) / "sample"
        sample.write_bytes(bytes(range(256)) * 32768)
        cases = {
            "shell pipeline": "printf benchmark | /bin/cat",
            "process snapshot": "proc list",
            "interface snapshot": "net interfaces",
            "SHA-256 (8 MiB)": f"hash '{sample}' sha256",
            "ELF report": "inspect /bin/ls",
            "sandbox launch": "sandbox -- /bin/true",
        }
        print(f"{args.samples} measured invocations per case after 3 warmups")
        print(f"{'Command':<22} {'Median (ms)':>12} {'p95 (ms)':>10}")
        for name, command in cases.items():
            try:
                median, p95 = measure(args.binary, command, args.samples)
            except subprocess.CalledProcessError as error:
                print(f"{name:<22} unavailable: {error.stderr.decode(errors='replace').strip()}")
            else:
                print(f"{name:<22} {median:12.2f} {p95:10.2f}")


if __name__ == "__main__":
    main()
