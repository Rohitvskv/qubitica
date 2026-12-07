"""Benchmark native serial, threaded and fused state-vector execution."""
import statistics
import subprocess
import sys
from pathlib import Path

probe = Path(sys.argv[1]).resolve()
print("workload,qubits,workers,fusion,median_ms,min_ms,max_ms", flush=True)
for workload, widths in (("structured", (12, 14, 16, 18, 20)), ("mixed", (14, 16, 18, 20))):
    settings = ((1, 0), (1, 1), (2, 0), (4, 0), (4, 1))
    for width in widths:
        for workers, fused in settings:
            args = [str(probe), str(width), str(workers), str(fused)]
            if workload == "mixed":
                args.append(workload)
            values = [float(value) for value in subprocess.check_output(args, text=True).split()]
            if len(values) != 5:
                raise RuntimeError(f"Expected five timings, got {values}")
            print(f"{workload},{width},{workers},{fused},{statistics.median(values):.3f},"
                  f"{min(values):.3f},{max(values):.3f}", flush=True)
