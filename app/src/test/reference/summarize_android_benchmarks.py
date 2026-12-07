"""Summarize the Android Vulkan probe's rotating warm benchmark."""
import argparse
from collections import defaultdict
import csv
import json
import math
from pathlib import Path
import statistics


def nearest_rank(samples, percentile):
    return samples[math.ceil(percentile * len(samples)) - 1]


def summarize(path):
    with path.open(newline="", encoding="utf-8-sig") as stream:
        rows = list(csv.DictReader(stream))
    groups = defaultdict(list)
    warmups = 0
    for row in rows:
        if int(row["trial"]) < 0:
            warmups += 1
            continue
        key = (int(row["width"]), int(row["gates"]), int(row["shots"]), row["backend"])
        elapsed_ns = int(row["elapsed_ns"])
        if elapsed_ns <= 0:
            raise ValueError(f"Invalid duration for {key}")
        groups[key].append(elapsed_ns)
    report = []
    for (width, gates, shots, backend), trials in sorted(groups.items()):
        samples = sorted(trials)
        report.append({
            "qubits": width,
            "gates": gates,
            "shots": shots,
            "backend": backend,
            "trials": len(samples),
            "median_ms": statistics.median(samples) / 1e6,
            "p95_ms": nearest_rank(samples, .95) / 1e6,
            "p99_ms": nearest_rank(samples, .99) / 1e6,
        })
    if not report:
        raise ValueError("No completed warm trials were found")
    return {"source": path.name, "discarded_warmups": warmups, "workloads": report}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("samples", type=Path, help="CSV output of the probe's benchmark command")
    parser.add_argument("output_prefix", type=Path, help="Path prefix for the summary CSV and JSON")
    parser.add_argument("--require-trials", type=int, default=30, help="Minimum warm trials per workload")
    args = parser.parse_args()
    if args.require_trials < 1:
        parser.error("--require-trials must be positive")
    result = summarize(args.samples)
    workloads = result["workloads"]
    incomplete = [row for row in workloads if row["trials"] < args.require_trials]
    if incomplete:
        parser.error(f"{len(incomplete)} workloads have fewer than {args.require_trials} warm trials")
    with args.output_prefix.with_suffix(".csv").open("w", newline="", encoding="utf-8") as stream:
        writer = csv.DictWriter(stream, fieldnames=list(workloads[0]))
        writer.writeheader()
        writer.writerows(workloads)
    args.output_prefix.with_suffix(".json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()

