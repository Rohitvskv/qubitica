# Qubitica

Qubitica is an Android quantum circuit editor and simulator. Build experiments visually or in OpenQASM 3, run them on-device, and inspect the resulting probabilities, quantum states, and measurement counts. The app combines a Kotlin and Jetpack Compose interface with four native C++ simulation engines and optional GPU acceleration.

## Screenshots

| Circuit editor | OpenQASM 3 editor |
| :---: | :---: |
| <img src="screenshot/01-circuit-editor.png" width="280" alt="Visual circuit editor showing a two-qubit Bell circuit"> | <img src="screenshot/02-openqasm-editor.png" width="280" alt="OpenQASM 3 source editor for the Bell circuit"> |

| Simulation results | Q-sphere visualization |
| :---: | :---: |
| <img src="screenshot/03-bell-simulation-results.png" width="280" alt="Bell circuit results showing exact probabilities of 50 percent each for 00 and 11"> | <img src="screenshot/04-state-visualization.png" width="280" alt="Q-sphere visualization of the two occupied Bell state basis states"> |

## Features

### Circuit workshop

- Build circuits on a qubit grid, inspect their gate sequence, and reorder or delete instructions.
- Add single-qubit, controlled, and parameterized gates, measurement, reset, and classical conditions for supported circuits.
- View or edit the same circuit in OpenQASM 3. Import and export supported programs as `.qasm` files.
- Start with built-in examples such as Grover search, the quantum Fourier transform, phase estimation, and quantum teleportation. Run analysis tools such as minimum finding with editable inputs.

### Four simulation engines

| Engine | Representation and use |
| --- | --- |
| **State Vector** | Evolves pure-state amplitudes for general circuits. Supports exact basis probabilities and state inspection where the run exposes that data. |
| **Density Matrix** | Represents mixed states and evolves supported noise channels. Use it to study how noise changes the state and measurement distribution. |
| **Stabilizer** | Uses a tableau representation for supported Clifford circuits. Useful for Clifford examples, measurement, and error-correction demonstrations. |
| **Matrix Product State (MPS)** | Represents the state as a chain of tensors. Inspect bond dimension and discarded weight, and configure truncation tolerance. The bond cap still applies at zero tolerance. |

Engine compatibility depends on the circuit, selected operations, and noise settings.

### CPU and GPU execution

- Run on the CPU or request **Vulkan**, **OpenGL ES compute**, or **Auto** on compatible devices.
- Auto mode considers engine and workload compatibility, estimated memory, and available device calibration when selecting a backend.
- The results show the engine and acceleration actually used. Eligible runs can fall back to CPU when GPU execution is unavailable.
- The native engine includes multithreaded CPU execution and GPU compute paths. Performance depends on the circuit, backend, and device.

### Noise, measurement, and results

- Configure supported bit-flip, phase-flip, depolarizing, amplitude-damping, phase-damping, and asymmetric readout errors.
- Set the shot count and an optional random seed for repeatable sampling with the same configuration.
- Compare sampled counts and exact probabilities when the selected engine makes both available.
- Explore available amplitudes and phases, the Q-sphere, Bloch-sphere views, and selected reduced states or measurement branches.
- Export simulation results for analysis outside the app.

### Save and recover experiments

- Save circuits locally and reopen them in the workshop. A configured Firebase project supports account-based cloud save and load.
- Pause, resume, or cancel a running simulation. Supported runs can continue in the background.
- Restore a saved circuit and its simulation settings after an interrupted run, then restart the simulation from the beginning.
