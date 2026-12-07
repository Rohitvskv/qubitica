"""Summarize cold and steady-state latencies from the native endurance matrix."""
import argparse
import csv
import math
from pathlib import Path
from statistics import median


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("report", type=Path)
    parser.add_argument("segments", type=Path, nargs="+")
    parser.add_argument("--warmup", type=float, default=30)
    opts = parser.parse_args()
    if opts.warmup < 0:
        parser.error("--warmup must be nonnegative")
    passed = {}
    for source in opts.segments:
        prefix = source.name.removesuffix("-segments.csv")
        with source.open(newline="", encoding="utf-8-sig") as file:
            for meta in csv.DictReader(file):
                if meta["status"] != "PASS":
                    continue
                engine, mode = meta["engine"], meta["mode"]
                path = source.with_name(f"{prefix}-{engine}-{mode}.csv")
                with path.open(newline="", encoding="utf-8-sig") as raw:
                    rows = [(float(row[9]), int(row[8]) / 1e6) for row in csv.reader(raw)
                            if len(row) > 9 and row[7] == "PASS"]
                if len(rows) != int(meta["completed_runs"]):
                    raise ValueError(f"Incomplete raw measurements for {engine}/{mode}")
                steady = sorted(ms for elapsed, ms in rows if elapsed >= opts.warmup)
                if not steady:
                    raise ValueError(f"No samples beyond the warm-up for {engine}/{mode}")
                def rank(q):
                    return steady[math.ceil(q * len(steady)) - 1]
                passed[engine, mode] = [engine, mode, meta["width"], meta["gates"],
                    meta["shots_per_run"], len(steady), rows[0][1], median(steady), rank(.95), rank(.99)]
    if not passed:
        parser.error("No completed segments")
    with opts.report.open("w", newline="", encoding="utf-8") as file:
        writer = csv.writer(file)
        writer.writerow(["engine", "mode", "qubits", "gates", "shots", "warm_samples",
                         "cold_ms", "warm_median_ms", "p95_ms", "p99_ms"])
        writer.writerows(passed.values())


if __name__ == "__main__":
    main()

