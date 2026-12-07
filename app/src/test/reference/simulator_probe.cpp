#include "quantum/circuit.h"
#include "quantum/density_matrix.h"
#include "quantum/mps.h"
#include "quantum/shot_engine.h"
#include <chrono>
#include <iostream>
#include <iomanip>
#include <string>
using namespace qubitica;
namespace {
using Clock = std::chrono::steady_clock;

double millis(Clock::duration elapsed) {
    return std::chrono::duration<double,std::milli>(elapsed).count();
}

int profileBackends() {
    std::cout << "backend,workload,qubits,trial,evolution_ms,extra_ms,state_bytes,peak_bond\n";
    for (const auto width : {6U, 8U, 9U}) {
        Circuit circuit{width, width};
        for (Qubit wire = 0; wire < width; ++wire) {
            circuit.instructions.push_back({GateOperation{Gate::H, {wire}}});
            if (wire) circuit.instructions.push_back({GateOperation{Gate::CX, {wire}, {wire - 1}}});
        }
        NoiseModel noise;
        noise.depolarizing = .02;
        noise.amplitudeDamping = .01;
        for (int trial = 0; trial < 6; ++trial) {
            const auto start = Clock::now();
            auto matrix = simulateDensityMatrix(circuit, noise);
            const auto evolved = Clock::now();
            const auto reduced = matrix.reduced({0, width - 1});
            const auto done = Clock::now();
            if (reduced.elements().size() != 16) return 2;
            if (trial) std::cout << "density,noisy," << width << ',' << trial << ','
                << millis(evolved - start) << ',' << millis(done - evolved) << ','
                << matrix.elements().size() * sizeof(DensityMatrix::Element) << ",0\n";
        }
    }
    for (const auto width : {8U, 12U}) for (const bool nonlocal : {false, true}) {
        for (int trial = 0; trial < 6; ++trial) {
            MpsState state(width);
            const auto start = Clock::now();
            for (Qubit wire = 0; wire < width / 2; ++wire) state.apply({Gate::H, {nonlocal ? wire : 2 * wire}});
            const auto localDone = Clock::now();
            for (Qubit wire = 0; wire < width / 2; ++wire) {
                const Qubit control = nonlocal ? wire : 2 * wire;
                // Both layouts prepare disjoint Bell pairs.
                const Qubit target = nonlocal ? wire + width / 2 : control + 1;
                state.apply({Gate::CX, {target}, {control}});
            }
            const auto done = Clock::now();
            if (trial) std::cout << "mps," << (nonlocal ? "nonlocal" : "adjacent") << ',' << width << ','
                << trial << ',' << millis(done - localDone) << ',' << millis(localDone - start) << ','
                << state.storageBytes() << ',' << state.statistics().peakBondDimension << '\n';
        }
    }
    return 0;
}
} // namespace

int main(int argc, char** argv) {
    if (argc == 2 && std::string(argv[1]) == "profile-backends") return profileBackends();
    std::cout << std::setprecision(17);
    if (argc > 1) {
        const auto n = static_cast<std::size_t>(std::stoi(argv[1]));
        const bool mixed = argc == 5 && std::string(argv[4]) == "mixed";
        Circuit c{n,n,{}};
        for (unsigned layer=0; layer<8; ++layer) {
            for(std::size_t q=0;q<n;++q) {
                c.instructions.push_back({mixed ? GateOperation{Gate::Ry, {q}, {}, {.37}}
                                                : GateOperation{Gate::H, {q}}});
                c.instructions.push_back({mixed ? GateOperation{Gate::Rz, {q}, {}, {-.21}}
                                                : GateOperation{Gate::T, {q}}});
            }
            for (std::size_t q = 1; q < n; q += 2) {
                const auto a = (q + layer) % n;
                const auto b = (q - 1 + layer) % n;
                c.instructions.push_back({mixed ? GateOperation{Gate::RXX, {a, b}, {}, {.43}}
                                                : GateOperation{Gate::CX, {a}, {b}}});
            }
        }
        if (argc >= 4) {
            ShotOptions options;
            options.seed = 174;
            options.shots = 32;
            options.maxExactOutcomes = 0;
            options.stateVectorThreads = static_cast<unsigned>(std::stoi(argv[2]));
            options.fuseIdealGatePairs = std::stoi(argv[3]) != 0;
            options.stateVectorParallelMinQubits = 0;
            for (int trial = 0; trial < 6; ++trial) {
                const auto start = std::chrono::steady_clock::now();
                const auto result = runShots(c, options);
                const auto stop = std::chrono::steady_clock::now();
                if (result.counts.empty()) return 2;
                if (trial) std::cout << std::chrono::duration<double, std::milli>(stop - start).count() << ' ';
            }
            std::cout << '\n';
            return 0;
        }
        StateVector state(n);
        for(int i=0;i<6;++i) {
            state.clear();
            const auto start=std::chrono::steady_clock::now();
            for(const auto& op:c.instructions) state.apply(std::get<GateOperation>(op.operation));
            const auto stop=std::chrono::steady_clock::now();
            if(i) std::cout << std::chrono::duration<double,std::milli>(stop-start).count() << " ";
        }
        std::cout << state.amplitudes().front().real() << " " << state.amplitudes().front().imag() << "\n";
        return 0;
    }
    std::string mode;
    Circuit c{};
    std::size_t k;
    std::cin >> mode >> c.qubits >> c.classicalBits >> k;
    for(std::size_t i=0;i<k;++i) {
        std::string gate; int a,b,cond,expected; double x,y,z,gamma;
        std::cin >> gate >> a >> b >> x >> y >> z >> gamma >> cond >> expected;
        Instruction inst;
        if(gate=="measure") inst.operation=Measurement{static_cast<Qubit>(a),static_cast<ClassicalBit>(b)};
        else if(gate=="reset") inst.operation=Reset{static_cast<Qubit>(a)};
        else {
            const GateDefinition* def=nullptr;
            for (const auto& item:gateCatalog()) if(item.name==gate) { def=&item; break; }
            if(!def) throw std::runtime_error("Unknown fixture gate "+gate);
            GateOperation op{def->gate,{static_cast<Qubit>(a)}};
            if(b>=0) (def->minimumControls ? op.controls : op.targets).push_back(static_cast<Qubit>(b));
            const std::vector<double> values{x,y,z,gamma};
            op.parameters.assign(values.begin(),values.begin()+def->parameters);
            inst.operation=op;
        }
        if(cond>=0) inst.condition=Condition{static_cast<ClassicalBit>(cond),expected!=0};
        c.instructions.push_back(inst);
    }
    if(mode=="vector") {
        auto state=simulateStateVector(c);
        for(auto v:state.amplitudes()) std::cout<<v.real()<<" "<<v.imag()<<"\n";
    } else if(mode=="vulkan") {
        ShotOptions options;
        options.shots = 1;
        options.seed = 4242;
        options.preferVulkan = true;
        options.captureTerminalState = true;
        const auto result = runShots(c, options);
        if (!result.usedVulkan) {
            std::cerr << "Vulkan reference case fell back to CPU" << std::endl;
            return 9;
        }
        const auto& state = std::get<StateVector>(result.terminalState);
        for(auto v : state.amplitudes()) std::cout << v.real() << " " << v.imag() << "\n";
    } else if(mode=="mps") {
        MpsState state(c.qubits);
        for(const auto& op:c.instructions) state.apply(std::get<GateOperation>(op.operation));
        for(std::size_t i=0;i<(std::size_t{1}<<c.qubits);++i){
            std::string bits(c.qubits,'0');
            for(std::size_t q=0;q<c.qubits;++q) if((i>>q)&1) bits[c.qubits-1-q]='1';
            auto v=state.amplitude(bits);
            std::cout<<v.real()<<" "<<v.imag()<<"\n";
        }
    } else if(mode=="density") {
        NoiseModel noise; std::cin>>noise.bitFlip>>noise.phaseFlip>>noise.depolarizing>>noise.amplitudeDamping>>noise.phaseDamping;
        auto state=simulateDensityMatrix(c,noise);
        for(auto v:state.elements()) std::cout<<v.real()<<" "<<v.imag()<<"\n";
    } else {
        int backend;
        ShotOptions options;
        std::cin>>backend>>options.shots>>options.noise.readoutZeroToOne>>options.noise.readoutOneToZero;
        std::cin >> options.noise.bitFlip >> options.noise.phaseFlip >> options.noise.depolarizing
                 >> options.noise.amplitudeDamping >> options.noise.phaseDamping;
        options.seed=4242;
        options.backend=backend==1?SimulationBackend::Stabilizer:backend==2?SimulationBackend::DensityMatrix:
            backend==3?SimulationBackend::Mps:SimulationBackend::StateVector;
        auto result=runShots(c,options);
        if(mode=="exact") {
            if(!result.exactProbabilities) throw std::runtime_error("Exact probabilities unavailable");
            for(const auto& [label,value]:*result.exactProbabilities) std::cout<<label<<" "<<value<<"\n";
        } else {
            for(const auto& [label,value]:result.counts) std::cout<<label<<" "<<value<<"\n";
        }
    }
}
