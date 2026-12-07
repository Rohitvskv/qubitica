"""Check native latency regressions between matching physical endurance matrices."""
import argparse
import csv
import math
from pathlib import Path


KEYS = ("engine", "mode", "width", "gates", "shots_per_run")


def read(path):
    with path.open(newline="", encoding="utf-8-sig") as stream:
        result = {}
        for row in csv.DictReader(stream):
            key = tuple(row[name] for name in KEYS)
            if key in result:
                raise ValueError(f"Duplicate case in {path.name}: {key}")
            result[key] = row
        return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("baseline", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("report", type=Path)
    parser.add_argument("--max-regression", type=float, default=.25)
    parser.add_argument("--min-runs", type=int, default=30)
    args = parser.parse_args()
    if not math.isfinite(args.max_regression) or args.max_regression < 0 or args.min_runs < 1:
        parser.error("Expected a nonnegative regression fraction and a positive sample count")
    base, new = read(args.baseline), read(args.candidate)
    if not base:
        parser.error("Baseline contains no measurements")
    failures = 0
    with args.report.open("w", newline="", encoding="utf-8") as stream:
        writer = csv.writer(stream)
        writer.writerow([*KEYS, "baseline_median_ms", "candidate_median_ms", "limit_ms", "status"])
        for key, previous in base.items():
            current = new.get(key, {})
            old_text = previous.get("median_latency_ms", "")
            new_text = current.get("median_latency_ms", "")
            limit = ""
            if previous.get("status") != "PASS" or current.get("status") != "PASS":
                status = "FAIL_MISSING_OR_FAILED_CASE"
            elif min(int(previous["completed_runs"]), int(current["completed_runs"])) < args.min_runs:
                status = "FAIL_INSUFFICIENT_SAMPLES"
            else:
                old_ms, new_ms = float(old_text), float(new_text)
                limit = old_ms * (1.0 + args.max_regression)
                if not (math.isfinite(limit) and math.isfinite(new_ms) and old_ms > 0 and new_ms > 0):
                    status = "FAIL_INVALID_LATENCY"
                else:
                    status = "PASS" if new_ms <= limit else "FAIL_LATENCY_REGRESSION"
            failures += status != "PASS"
            writer.writerow([*key, old_text, new_text, limit, status])
    return int(failures > 0)


if __name__ == "__main__":
    raise SystemExit(main())

