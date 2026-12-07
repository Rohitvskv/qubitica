from qiskit import QuantumCircuit
from qiskit.quantum_info import Statevector
from qiskit_aer import AerSimulator
from qiskit_aer.noise import NoiseModel, ReadoutError
from itertools import product
from collections import defaultdict
u=QuantumCircuit(3); u.x(1); u.h(0); u.cx(0,2)
noise=[[.87,.13],[.21,.79]]
model=NoiseModel(); model.add_all_qubit_readout_error(ReadoutError(noise))
ops=[(0,1),(1,1),(2,0)]
exact=defaultdict(float)
for key, prob in Statevector.from_instruction(u).probabilities_dict().items():
    for sampled in product(range(2), repeat=3):
        memory=[0]*3; weight=float(prob)
        for (q,c), out in zip(ops,sampled):
            memory[c]=out; weight *= noise[int(key[-1-q])][out]
        exact[''.join(map(str,reversed(memory)))]+=weight
print('Statevector probabilities',Statevector.from_instruction(u).probabilities_dict())
print('Exact chronological overwrite',dict(exact))
def check(label, mapping, method, barrier=False, noisy=True):
    qc=QuantumCircuit(3,3); qc.compose(u,inplace=True)
    for i,(q,c) in enumerate(mapping):
        qc.measure(q,c)
        if barrier and i==0: qc.reset(q)
    sim=AerSimulator(method=method,noise_model=model if noisy else None, enable_truncation=False)
    r=sim.run(qc,shots=20000,seed_simulator=991).result()
    print(label,method,r.results[0].metadata.get('measure_sampling'),r.get_counts())
for method in ('statevector','stabilizer','density_matrix'):
    check('duplicate target',ops,method)
    check('duplicate target/reset after first',ops,method,True)
    check('unique destination (scratch c2)',[(0,2),(1,1),(2,0)],method)
    check('remove overwritten measurement',ops[1:],method)
    check('duplicate target/no noise',ops,method,noisy=False)
