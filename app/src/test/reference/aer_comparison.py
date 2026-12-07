import os
os.environ["OMP_NUM_THREADS"] = "1"
os.environ["OPENBLAS_NUM_THREADS"] = "1"
import subprocess, sys
from pathlib import Path
import numpy as np
import qiskit
import qiskit_aer
from qiskit import QuantumCircuit, transpile
from qiskit_aer import AerSimulator
from qiskit_aer.noise import NoiseModel, ReadoutError, pauli_error, depolarizing_error, amplitude_damping_error, phase_damping_error

probe = Path(sys.argv[1]).resolve()
def gate(name, a, b=-1, values=(), cond=-1, expected=1):
    return name,a,b,tuple(values),cond,expected
def send(mode, n, m, ops, options=""):
    rows = [f"{mode} {n} {m} {len(ops)}"]
    for g,a,b,v,c,e in ops:
        rows.append(" ".join(map(str,(g,a,b,*v,*(0,)*(4-len(v)),c,e))))
    out = subprocess.check_output([str(probe)], input="\n".join(rows+[options])+"\n", text=True)
    if mode == "shots":
        return dict((key,int(count)) for key,count in (line.split() for line in out.splitlines()))
    arr = np.array([list(map(float,line.split())) for line in out.splitlines()])
    return arr[:,0]+1j*arr[:,1]
def circuit(n, m, ops, channels=()):
    qc = QuantumCircuit(n,m)
    control={"CX","CY","CZ","CP","CU","CRx","CRy","CRz","CH"}
    rename = {"SWAP":"swap", "ISwap":"iswap","U3":"u","I":"id","Sdg":"sdg"}
    for name,a,b,params,cond,expected in ops:
        def append():
            if name == "measure": qc.measure(a,b)
            elif name == "reset": qc.reset(a)
            else:
                wires = [a] if b < 0 else [b,a] if name in control else [a,b]
                getattr(qc,rename.get(name,name.lower()))(*params,*wires)
                for q in wires:
                    for channel in channels:
                        qc.append(channel,[q])
        if cond<0: append()
        else:
            with qc.if_test((qc.clbits[cond],bool(expected))): append()
    return qc
def aer(qc, method, **options):
    backend = AerSimulator(method=method, max_parallel_threads=1, precision="double")
    result = backend.run(transpile(qc, backend=backend, optimization_level=0, seed_transpiler=411), **options).result()
    if not result.success: raise RuntimeError(result.status)
    return result
def state_error(a,b):
    overlap = np.vdot(b,a)
    return np.max(np.abs(a-b*overlap/abs(overlap)))
print("Versions", qiskit.__version__, qiskit_aer.__version__)
rng = np.random.default_rng(498)
one = [("H",0),("T",0),("Y",0),("Sdg",0),("Rx",1),("Ry",1),("Rz",1),("P",1),("U3",3)]
two = [("CX",0),("CY",0),("CH",0),("CP",1),("CU",4),("CRx",1),("CRy",1),("CRz",1),("SWAP",0),("ISwap",0),("RXX",1),("RYY",1),("RZZ",1)]
errors = {"vector":[], "mps":[]}
for index in range(16):
    n=5
    ops = [gate("H",q) for q in range(n)]
    for j in range(40):
        gates = one if j%2==0 else two
        name,arity=gates[(j//2+index)%len(gates)]
        a,b=map(int,rng.choice(n,2,replace=False))
        ops.append(gate(name,a,b if gates is two else -1,rng.uniform(-2,2,arity)))
    qc=circuit(n,0,ops); qc.save_statevector()
    ref=np.asarray(aer(qc,"statevector").data()["statevector"])
    for mode in errors:
        errors[mode].append(float(state_error(send(mode,n,0,ops),ref)))
print("Ideal 16 fixtures worst max amplitude errors", {k:max(v) for k,v in errors.items()})
assert all(max(v)<1e-10 for v in errors.values())

# Exercise accumulated precision without the Android editor's operation cap.
deep_rng = np.random.default_rng(704922)
deep_choices = (("H", 0, False), ("T", 0, False), ("Rx", 1, False),
                ("Rz", 1, False), ("CX", 0, True), ("RXX", 1, True))
for depth in (100, 1000, 10000):
    n = 5
    ops = []
    for index in range(depth):
        name, arity, two_qubit = deep_choices[index % len(deep_choices)]
        a, b = map(int, deep_rng.choice(n, 2, replace=False))
        ops.append(gate(name, a, b if two_qubit else -1, deep_rng.uniform(-2, 2, arity)))
    qc = circuit(n, 0, ops)
    qc.save_statevector()
    expected = np.asarray(aer(qc, "statevector").data()["statevector"])
    actual = send("vector", n, 0, ops)
    error = float(state_error(actual, expected))
    norm_error = float(abs(np.vdot(actual, actual).real - 1))
    print(f"Deep vector gates={depth} max_amplitude_error={error:.3g} norm_error={norm_error:.3g}")
    assert error < 1e-10 and norm_error < 1e-10

noise = (.09,.12,.18,.24,.31)
channels = [pauli_error([("X",noise[0]),("I",1-noise[0])]), pauli_error([("Z",noise[1]),("I",1-noise[1])]),
            depolarizing_error(noise[2],1),amplitude_damping_error(noise[3]), phase_damping_error(noise[4])]
density_errors=[]
for index in range(8):
    n=3
    ops=[gate("H",index%n),gate("Ry",(index+1)%n,values=(0.2+index*.19,)),gate("CX",(index+2)%n,index%n),
         gate("reset",(index+1)%n),gate("RXX",index%n,(index+1)%n,values=(.39,))]
    qc=circuit(n,0,ops,[c.to_instruction() for c in channels]); qc.save_density_matrix()
    ref=np.asarray(aer(qc,"density_matrix").data()["density_matrix"])
    got=send("density",n,0,ops," ".join(map(str,noise))).reshape((8,8))
    density_errors.append(float(np.max(np.abs(got-ref))))
print("Noisy density 8 fixtures worst max entry error",max(density_errors))
assert max(density_errors)<1e-10

shots=20000
dynamic=[gate("H",0),gate("CX",1,0),gate("measure",0,0),gate("reset",0),gate("X",2,cond=0),
         gate("measure",1,2),gate("measure",2,1),gate("measure",0,0)]
remap=[gate("X",1),gate("H",0),gate("CX",2,0),gate("measure",0,1),gate("measure",1,1),gate("measure",2,0)]
def tv(a,b):
    return sum(abs(a.get(k,0)-b.get(k,0)) for k in a.keys()|b.keys())/(2*shots)
for name,ops,p01,p10 in [("dynamic",dynamic,0,0),("dynamic deterministic readout",dynamic,1,1),("terminal remap asymmetric readout",remap,.13,.21)]:
    model=NoiseModel()
    if p01 or p10: model.add_all_qubit_readout_error(ReadoutError([[1-p01,p01],[p10,1-p10]]))
    qc=circuit(3,3,ops)
    ref=aer(qc,"stabilizer",shots=shots,seed_simulator=991,noise_model=model).get_counts()
    distances=[]
    for b in range(4):
        got=send("shots",3,3,ops,f"{b} {shots} {p01} {p10}")
        assert sum(got.values())==shots
        distances.append(tv(got,ref))
        if distances[-1]>.035: print("Distribution discrepancy",name,b,got,ref)
    print(name,"TV by backend", distances)
    if name.startswith("terminal"):
        expected = {"000": .21*.54, "001": .21*.46, "010": .79*.54, "011": .79*.46}
        def analytic_tv(counts):
            return sum(abs(counts.get(k,0)/shots-expected.get(k,0)) for k in counts.keys()|expected.keys())/2
        oracle_distances=[analytic_tv(send("shots",3,3,ops,f"{b} {shots} {p01} {p10}")) for b in range(4)]
        print("terminal remap exact target",expected,"Qubitica TV",oracle_distances,"Aer terminal TV",analytic_tv(ref))
        qc.reset(0)
        aer_trajectory=aer(qc,"statevector",shots=shots,seed_simulator=991,noise_model=model).get_counts()
        print("Aer terminal remap with final reset",aer_trajectory,"TV to analytic",analytic_tv(aer_trajectory))
        assert max(oracle_distances)<.02
    else:
        assert max(distances)<.035
