package com.kdei.qubitica

enum class NoiseChannel(val title: String) {
    BIT_FLIP("Bit flip"),
    PHASE_FLIP("Phase flip"),
    DEPOLARIZING("Depolarizing"),
    AMPLITUDE_DAMPING("Amplitude damping"),
    PHASE_DAMPING("Phase damping"),
    READOUT_ZERO_TO_ONE("Readout 0 → 1"),
    READOUT_ONE_TO_ZERO("Readout 1 → 0");

    fun supports(backend: SimulatorBackend) =
        backend != SimulatorBackend.STABILIZER || this !in setOf(AMPLITUDE_DAMPING, PHASE_DAMPING)
}

data class SimulationNoise(private val probabilities: Map<NoiseChannel, Double> = emptyMap()) {
    operator fun get(channel: NoiseChannel) = probabilities[channel] ?: 0.0

    fun with(channel: NoiseChannel, probability: Double): SimulationNoise {
        require(probability in 0.0..1.0)
        return SimulationNoise(if (probability == 0.0) probabilities - channel
            else probabilities + (channel to probability))
    }

    fun withoutUnsupported(backend: SimulatorBackend) =
        SimulationNoise(probabilities.filterKeys { it.supports(backend) })

    internal fun nativeProbabilities() = NoiseChannel.entries.map { this[it] }.toDoubleArray()
}
