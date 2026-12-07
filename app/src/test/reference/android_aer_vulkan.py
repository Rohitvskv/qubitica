"""Compare Vulkan or CPU circuit results against Qiskit Aer on Android."""
import argparse
import csv
import os
import subprocess

os.environ.setdefault("OPENBLAS_NUM_THREADS", "1")
os.environ.setdefault("OMP_NUM_THREADS", "1")
import numpy as np
from qiskit import QuantumCircuit
from qiskit_aer import AerSimulator


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("serial")
    parser.add_argument("remote_probe")
    parser.add_argument("csv")
    parser.add_argument("--adb", default="adb")
    parser.add_argument("--cases", type=int, default=16)
    parser.add_argument("--backend", choices=("vulkan", "vector"), default="vulkan")
    args = parser.parse_args()
    if args.cases < 1:
        parser.error("--cases must be positive")
    rng = np.random.default_rng(82127)
    aer = AerSimulator(method="statevector", precision="double", max_parallel_threads=1)
    with open(args.csv, "w", newline="") as stream:
        out = csv.writer(stream)
        out.writerow(["seed", "case", "qubits", "gates", "max_amplitude_error", "total_variation", "norm_error"])
        for case in range(args.cases):
            width = (6, 8, 10)[case % 3]
            qc = QuantumCircuit(width)
            ops = []
            for block in range(12):
                wire, other = (int(v) for v in rng.choice(width, size=2, replace=False))
                for _ in range(8):
                    gate = str(rng.choice(["Rx", "Ry", "Rz"]))
                    angle = float(rng.uniform(-np.pi, np.pi))
                    getattr(qc, gate.lower())(angle, wire)
                    ops.append(f"{gate} {wire} -1 {angle} 0 0 0 -1 1")
                if block % 3 == 0:
                    qc.swap(wire, other)
                    ops.append(f"SWAP {wire} {other} 0 0 0 0 -1 1")
                else:
                    qc.cx(other, wire)
                    ops.append(f"CX {wire} {other} 0 0 0 0 -1 1")
            qc.save_statevector()
            reference = np.asarray(aer.run(qc).result().data()["statevector"])
            payload = f"{args.backend} {width} 0 {len(ops)}\n" + "\n".join(ops) + "\n"
            output = subprocess.check_output(
                [args.adb, "-s", args.serial, "shell", "-T", args.remote_probe],
                input=payload, text=True, timeout=60,
            )
            data = np.loadtxt(output.splitlines())
            actual = data[:, 0] + 1j * data[:, 1]
            overlap = np.vdot(actual, reference)
            error = np.max(np.abs(actual * overlap / abs(overlap) - reference))
            tv = np.abs(np.abs(actual) ** 2 - np.abs(reference) ** 2).sum() / 2
            norm_error = abs(np.vdot(actual, actual).real - 1)
            out.writerow([82127, case, width, len(ops), error, tv, norm_error])
            stream.flush()
            assert error < 2e-5 and tv < 2e-5 and norm_error < 1e-10, (case, error, tv, norm_error)


if __name__ == "__main__":
    main()

