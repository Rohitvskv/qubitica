"""Flag persistent native RSS growth within the same Android benchmark process."""
import argparse
from collections import defaultdict
import csv
from datetime import datetime
from pathlib import Path
from statistics import median


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("samples", type=Path)
    parser.add_argument("report", type=Path)
    parser.add_argument("--warmup-seconds", type=int, default=45)
    parser.add_argument("--minimum-growth-kib", type=int, default=2048)
    args = parser.parse_args()
    if args.warmup_seconds < 0 or args.minimum_growth_kib < 1:
        parser.error("Warm-up must be nonnegative and the growth threshold must be positive.")
    groups = defaultdict(list)
    with args.samples.open(newline="", encoding="utf-8-sig") as f:
        for row in csv.DictReader(f):
            if row["resident_kib"]:
                key = row["engine"], row["mode"], row["pid"]
                groups[key].append((datetime.fromisoformat(row["time"]), int(row["resident_kib"])))
    flagged = False
    with args.report.open("w", newline="", encoding="utf-8") as f:
        writer = csv.writer(f)
        writer.writerow(["engine", "mode", "pid", "post_warmup_samples", "early_median_kib",
                         "late_median_kib", "growth_kib", "limit_kib", "status"])
        for key, samples in groups.items():
            samples.sort()
            start = samples[0][0]
            observed = [rss for clock, rss in samples if (clock - start).total_seconds() >= args.warmup_seconds]
            if len(observed) < 6:
                writer.writerow([*key, len(observed), "", "", "", "", "INSUFFICIENT_SAMPLES"])
                continue
            window = max(3, len(observed) // 4)
            early = median(observed[:window])
            late = median(observed[-window:])
            delta = late - early
            limit = max(args.minimum_growth_kib, early * .10)
            status = "PERSISTENT_GROWTH" if delta > limit else "WITHIN_LIMIT"
            writer.writerow([*key, len(observed), early, late, delta, limit, status])
            flagged |= status == "PERSISTENT_GROWTH"
    return int(flagged)


if __name__ == "__main__":
    raise SystemExit(main())

