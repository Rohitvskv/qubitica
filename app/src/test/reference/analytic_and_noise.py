import os
from pathlib import Path
import subprocess, sys
os.environ["OMP_NUM_THREADS"]="1"
from qiskit import QuantumCircuit
from qiskit_aer import AerSimulator
from qiskit_aer.noise import pauli_error, depolarizing_error, amplitude_damping_error, phase_damping_error
probe = Path(sys.argv[1]).resolve()
def native(mode, ops, backend, probabilities, gate_noise):
    lines=[f"{mode} 3 3 {len(ops)}"]
    lines += [f"{g} {a} {b} 0 0 0 0 -1 1" for g,a,b in ops]
    lines += [" ".join(map(str,(backend,20000,*probabilities,*gate_noise)))]
    out=subprocess.check_output([str(probe)],input="\n".join(lines)+"\n",text=True)
    return {key:float(count) for key,count in (line.split() for line in out.splitlines())}
remap=[("X",1,-1),("H",0,-1),("CX",2,0),("measure",0,1),("measure",1,1),("measure",2,0)]
analytic={"000":.1134,"001":.0966,"010":.4266,"011":.3634}
for b in (0,2):
    dist=native("exact",remap,b,(.13,.21),(0,)*5)
    assert max(abs(dist[k]-analytic[k]) for k in analytic)<1e-12
    print("Exact overwrite",b,dist,flush=True)

noise=(.09,.12,.18,.24,.31)
channels=(pauli_error([("X",noise[0]),("I",1-noise[0])]),pauli_error([("Z",noise[1]),("I",1-noise[1])]),
          depolarizing_error(noise[2],1),amplitude_damping_error(noise[3]),phase_damping_error(noise[4]))
qc=QuantumCircuit(3,3)
ops=[("H",0,-1),("CX",1,0),("X",2,-1)]
for g,a,b in ops:
    if b < 0: getattr(qc,g.lower())(a)
    else: qc.cx(b,a)
    for q in ([a] if b<0 else [a,b]):
        for channel in channels: qc.append(channel.to_instruction(),[q])
for q in range(3):
    qc.measure(q,q); ops.append(("measure",q,q))
ref=AerSimulator(method="density_matrix",max_parallel_threads=1).run(qc,shots=20000,seed_simulator=157).result().get_counts()
for b in (0,2,3):
    got=native("shots",ops,b,(0,0),noise)
    distance=sum(abs(got.get(k,0)-ref.get(k,0)) for k in got.keys()|ref.keys())/40000
    print("Gate-noisy terminal shots",b,"TV",distance,flush=True)
    assert distance<.035

