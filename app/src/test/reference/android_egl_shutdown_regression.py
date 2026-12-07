"""Replay all 39 reported EGL shutdown crashes in fresh Android processes."""
import argparse
import csv
import subprocess
from pathlib import Path


def cases():
    for engine, maximum in [("density_matrix", 10), ("stabilizer", 25), ("mps", 25)]:
        for width in range(10, maximum + 1):
            yield engine, width, 256, 96
        for gates in (96, 2000):
            yield engine, maximum, 65536, gates


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("serial")
    parser.add_argument("binary", type=Path)
    parser.add_argument("csv", type=Path)
    parser.add_argument("--adb", default="adb")
    args = parser.parse_args()
    command = [args.adb, "-s", args.serial]
    remote = "/data/local/tmp/qubitica-egl-shutdown-probe"
    subprocess.run([*command, "push", str(args.binary), remote], check=True)
    subprocess.run([*command, "shell", "chmod", "755", remote], check=True)
    passed = 0
    with args.csv.open("w", newline="", encoding="utf-8") as stream:
        writer = csv.writer(stream)
        writer.writerow(["engine", "qubits", "shots", "gates", "verified_gpu_result", "exit_code", "status"])
        for engine, width, shots, gates in cases():
            try:
                result = subprocess.run(
                    [*command, "shell", remote, engine, str(width), str(shots), str(gates)],
                    capture_output=True, text=True, timeout=420,
                )
                verified = "GPU_RESULT_VERIFIED" in result.stdout.splitlines()
                code = result.returncode
                status = "PASS" if verified and code == 0 else "FAIL"
            except subprocess.TimeoutExpired:
                verified, code, status = False, 124, "TIMEOUT"
            writer.writerow([engine, width, shots, gates, int(verified), code, status])
            stream.flush()
            passed += status == "PASS"
    print(f"{passed}/39 EGL process exits passed")
    return 0 if passed == 39 else 1


if __name__ == "__main__":
    raise SystemExit(main())

