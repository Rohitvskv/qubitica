package com.kdei.qubitica

import kotlin.math.PI
import kotlin.math.E

class QasmException(val line: Int, detail: String) :
    IllegalArgumentException("Line $line: $detail")

object OpenQasm {
    const val MAX_SOURCE_LENGTH = 65_536

    private val gates = mapOf(
        "id" to CircuitGate.I, "h" to CircuitGate.H,
        "x" to CircuitGate.X, "y" to CircuitGate.Y, "z" to CircuitGate.Z,
        "s" to CircuitGate.S, "sdg" to CircuitGate.SDG,
        "t" to CircuitGate.T, "tdg" to CircuitGate.TDG,
        "sx" to CircuitGate.SX, "inv @ sx" to CircuitGate.SXDG,
        "p" to CircuitGate.P, "rx" to CircuitGate.RX, "ry" to CircuitGate.RY,
        "rz" to CircuitGate.RZ, "cx" to CircuitGate.CX, "cy" to CircuitGate.CY,
        "cz" to CircuitGate.CZ, "ch" to CircuitGate.CH, "ctrl @ s" to CircuitGate.CS,
        "ctrl @ t" to CircuitGate.CT, "cp" to CircuitGate.CP, "crx" to CircuitGate.CRX,
        "cry" to CircuitGate.CRY, "crz" to CircuitGate.CRZ, "swap" to CircuitGate.SWAP,
        "ccx" to CircuitGate.CCX, "ctrl @ swap" to CircuitGate.CSWAP,
        "ctrl(2) @ y" to CircuitGate.CCY, "ctrl(2) @ z" to CircuitGate.CCZ,
        "ctrl(2) @ h" to CircuitGate.CCH, "ctrl(2) @ p" to CircuitGate.CCP,
        "U" to CircuitGate.U, "u1" to CircuitGate.U1, "u2" to CircuitGate.U2, "u3" to CircuitGate.U3
    )
    private val aliases = mapOf("u" to "U", "CX" to "cx", "phase" to "p", "cphase" to "cp", "ctrl(2) @ x" to "ccx",
        "ctrl @ x" to "cx", "ctrl @ y" to "cy", "ctrl @ z" to "cz", "ctrl @ h" to "ch",
        "ctrl @ p" to "cp", "ctrl @ rx" to "crx", "ctrl @ ry" to "cry", "ctrl @ rz" to "crz",
        "inv @ s" to "sdg", "inv @ t" to "tdg", "inv @ sdg" to "s", "inv @ tdg" to "t")
    private val names = gates.entries.associate { (name, gate) -> gate to name }
    private val token = Regex("""//[^\r\n]*|/\*[\s\S]*?(?:\*/|\z)|\s+|[A-Za-z_][A-Za-z_0-9]*|(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)(?:[eE][+-]?[0-9]+)?|"[^"\r\n]*"|==|!=|->|[^\s]""")

    fun parse(source: String, title: String = "OpenQASM circuit"): CircuitDocument {
        if (source.length > MAX_SOURCE_LENGTH) throw QasmException(1, "Source exceeds $MAX_SOURCE_LENGTH characters")
        return Parser(source.removePrefix("\uFEFF")).parse(title)
    }

    fun generate(document: CircuitDocument): String = buildString {
        appendLine("OPENQASM 3.0;")
        appendLine("include \"stdgates.inc\";")
        appendLine("qubit[${document.qubits}] q;")
        if (document.classicalWidth > 0 && (document.classicalBits != null || document.steps.any { it.gate == CircuitGate.MEASURE || it.condition != null })) {
            appendLine("bit[${document.classicalWidth}] c;")
        }
        document.steps.forEach { step ->
            val statement = when (step.gate) {
                CircuitGate.MEASURE -> "c[${step.recordedBit}] = measure q[${step.target}];"
                CircuitGate.RESET -> "reset q[${step.target}];"
                else -> {
                    val name = when (step.gate) {
                        CircuitGate.MCX -> if (step.controls.size > 2) "ctrl(${step.controls.size}) @ x" else null
                        CircuitGate.MCY -> if (step.controls.size > 2) "ctrl(${step.controls.size}) @ y" else null
                        CircuitGate.MCZ -> if (step.controls.size > 2) "ctrl(${step.controls.size}) @ z" else null
                        CircuitGate.MCP -> if (step.controls.size > 2) "ctrl(${step.controls.size}) @ p" else null
                        else -> names[step.gate]
                    }
                    if (name == null) {
                        appendLine(extension(step))
                        return@forEach
                    }
                    val angle = if (step.angles.isEmpty()) "" else step.angles.joinToString(", ", "(", ")")
                    val operands = (step.controls + step.targets)
                        .joinToString(", ") { "q[$it]" }
                    "$name$angle $operands;"
                }
            }
            val condition = step.condition
            appendLine(if (condition == null) statement else
                "if (c[${condition.bit}] == ${if (condition.expected) 1 else 0}) { $statement }")
        }
    }

    private fun extension(step: CircuitStep): String = buildString {
        append("pragma qubitica.gate ").append(step.gate.id)
        append(step.angles.joinToString(",", "(", ")"))
        append(" ").append(step.controls.size).append(" ")
        append((step.controls + step.targets).joinToString(",") { "q[$it]" })
        if (step.markedInputs.isNotEmpty()) append(step.markedInputs.joinToString(",", " marked(", ")"))
        if (step.reflectionAxis.isNotEmpty()) {
            append(step.reflectionAxis.joinToString(",", " axis(", ")") { "${it.real},${it.imaginary}" })
        }
        step.condition?.let { append(" if (c[${it.bit}] == ${if (it.expected) 1 else 0})") }
    }

    private data class Token(val value: String, val line: Int)
    private data class Register(val width: Int, val indexed: Boolean, val offset: Int)
    private data class WireReference(val wires: List<Int>, val wholeArray: Boolean)

    private class Parser(source: String) {
        private var line = 1
        private val tokens = token.findAll(source).mapNotNull { match ->
            val value = match.value
            val at = line
            line += value.count { it == '\n' }
            if (value.startsWith("/*") && (value.length < 4 || !value.endsWith("*/"))) {
                throw QasmException(at, "Unterminated block comment")
            }
            if (value.isBlank() || value.startsWith("//") || value.startsWith("/*")) null else Token(value, at)
        }.toList() + Token("", line)
        private var position = 0
        private val qubits = mutableMapOf<String, Register>()
        private val bits = mutableMapOf<String, Register>()
        private var quantumWidth = 0
        private var classicalWidth = 0
        private var standardGates = false
        private val current get() = tokens[position]

        fun parse(title: String): CircuitDocument {
            expect("OPENQASM")
            if (current.value !in setOf("3", "3.0")) fail("Expected OpenQASM version 3.0")
            position++
            expect(";")
            if (take("include")) {
                expect("\"stdgates.inc\"")
                expect(";")
                standardGates = true
            }
            while (current.value == "qubit" || current.value == "bit") register(take("bit"))
            if (quantumWidth == 0) fail("Declare at least one qubit before operations")

            val steps = mutableListOf<CircuitStep>()
            fun append(operations: List<CircuitStep>, at: Token) {
                if (steps.size + operations.size > CircuitDocument.MAX_STEPS) {
                    throw QasmException(at.line, "Circuit exceeds the step limit")
                }
                steps += operations
            }
            while (current.value.isNotEmpty()) {
                val start = current
                val condition = if (take("if")) readCondition() else null
                if (condition != null && take("{")) {
                    while (!take("}")) append(operation(condition), current)
                } else append(operation(condition), start)
            }
            return CircuitDocument(title, quantumWidth, steps,
                classicalWidth.takeIf { it != quantumWidth && bits.isNotEmpty() })
        }

        private fun register(classical: Boolean) {
            val start = current
            if (!classical) expect("qubit")
            val indexed = take("[")
            val width = if (indexed) integer().also { expect("]") } else 1
            val name = identifier()
            val offset = if (classical) classicalWidth else quantumWidth
            val limit = if (classical) CircuitDocument.MAX_CLASSICAL_BITS else CircuitDocument.MAX_QUBITS
            if (width !in 1..(limit - offset)) throw QasmException(start.line, "Combined register width exceeds $limit")
            if (name in qubits || name in bits) throw QasmException(start.line, "Register '$name' is already declared")
            expect(";")
            if (classical) {
                bits[name] = Register(width, indexed, offset)
                classicalWidth += width
            } else {
                qubits[name] = Register(width, indexed, offset)
                quantumWidth += width
            }
        }

        private fun readCondition(): ClassicalCondition {
            expect("(")
            val reference = readWires(bits)
            val bit = reference.singleOrNull() ?: fail("Use one classical bit in a condition")
            val expected = when {
                take("==") -> bitValue()
                take("!=") -> !bitValue()
                else -> true
            }
            expect(")")
            return ClassicalCondition(bit, expected)
        }

        private fun bitValue() = when {
            take("0") || take("false") -> false
            take("1") || take("true") -> true
            else -> fail("Expected classical value 0 or 1")
        }

        private fun operation(condition: ClassicalCondition?): List<CircuitStep> {
            val start = current
            if (take("pragma")) {
                if (condition != null) fail("Put the classical condition on the Qubitica gate directive")
                return listOf(readExtension(start))
            }
            if (take("reset")) {
                val targets = readWires(qubits)
                expect(";")
                return targets.map { CircuitStep(CircuitGate.RESET, it, condition = condition) }
            }
            if (start.value == "measure" || start.value in bits) {
                if (condition != null) fail("Conditional measurement is unsupported")
                val (targets, destinations) = if (take("measure")) {
                    val from = readWires(qubits)
                    expect("->")
                    from to readWires(bits)
                } else {
                    val into = readWires(bits)
                    expect("=")
                    expect("measure")
                    readWires(qubits) to into
                }
                expect(";")
                if (targets.size != destinations.size) throw QasmException(start.line, "Measurement register lengths differ")
                return targets.zip(destinations).map { (target, destination) ->
                    CircuitStep(CircuitGate.MEASURE, target, measurementBit = destination.takeIf { it != target })
                }
            }

            val prefix = identifier()
            val explicitControl = if (prefix == "ctrl" && take("(")) integer().also { expect(")") } else null
            val controlled = prefix == "ctrl" || prefix == "negctrl"
            val inverse = prefix == "inv"
            val modifier = controlled || inverse
            if (modifier) expect("@")
            val base = if (modifier) identifier() else prefix
            val controlCount = explicitControl ?: 1
            if (controlled && controlCount !in 1 until CircuitDocument.MAX_QUBITS) {
                throw QasmException(start.line, "Invalid control count")
            }
            val key = when {
                controlled && controlCount == 1 -> "ctrl @ $base"
                controlled -> "ctrl($controlCount) @ $base"
                inverse -> "inv @ $base"
                else -> base
            }
            val negateAngle = inverse && base in setOf("p", "rx", "ry", "rz")
            val gate = gates[aliases[key] ?: key]
                ?: (if (negateAngle) gates[base] else null)
                ?: (if (controlled && controlCount > 2) when (base) {
                    "x" -> CircuitGate.MCX
                    "y" -> CircuitGate.MCY
                    "z" -> CircuitGate.MCZ
                    "p" -> CircuitGate.MCP
                    else -> null
                } else null)
                ?: throw QasmException(start.line, "Unsupported operation '$key'")
            if (!standardGates && gate != CircuitGate.U) throw QasmException(start.line, "Include stdgates.inc to use standard gates")

            val angleCount = if (gate.usesAngle) 1 + gate.extraAngleCount else 0
            val angles = if (angleCount == 0) emptyList() else {
                expect("(")
                List(angleCount) { index ->
                    if (index != 0) expect(",")
                    val value = expression()
                    if (!value.isFinite()) fail("Angle must be finite")
                    if (negateAngle) -value else value
                }.also { expect(")") }
            }
            val controls = if (controlled) controlCount else if (gate.usesSecondControl) 2 else if (gate.usesControl) 1 else 0
            val operands = List(controls + if (gate.usesSecondTarget) 2 else 1) { index ->
                if (index > 0) expect(",")
                readWireReference(qubits)
            }
            expect(";")
            val lanes = operands.maxOf { it.wires.size }
            if (operands.any { it.wholeArray && it.wires.size != lanes }) {
                throw QasmException(start.line, "Broadcast register lengths differ")
            }
            return List(lanes) { lane ->
                val wires = operands.map { ref -> if (ref.wholeArray) ref.wires[lane] else ref.wires.first() }
                if (wires.distinct().size != wires.size) throw QasmException(start.line, "Qubit operands must be distinct")
                val targets = wires.drop(controls)
                val controlWires = wires.take(controls)
                CircuitStep(
                    gate, targets.first(), controlWires.firstOrNull(), angles.firstOrNull(),
                    targets.getOrNull(1), condition,
                    secondControl = controlWires.getOrNull(1).takeIf { gate.usesSecondControl },
                    additionalControls = controlWires.drop(if (gate.usesSecondControl) 2 else 1),
                    additionalAngles = angles.drop(1)
                )
            }.let { expanded ->
                if (prefix != "negctrl") expanded else expanded.flatMap { gateStep ->
                    val flips = gateStep.controls.map { CircuitStep(CircuitGate.X, it, condition = condition) }
                    flips + gateStep + flips
                }
            }
        }

        private fun readExtension(start: Token): CircuitStep {
            expect("qubitica")
            expect(".")
            expect("gate")
            val id = identifier()
            val gate = CircuitGate.entries.firstOrNull { it.id == id }
                ?: throw QasmException(start.line, "Unknown Qubitica gate '$id'")
            if (gate == CircuitGate.MEASURE || gate == CircuitGate.RESET) fail("Use measure or reset directly")
            val angles = readExtensionList(CircuitDocument.MAX_QUBITS) { expression() }
            val controlCount = integer()
            if (controlCount !in 0 until quantumWidth) fail("Invalid control count")
            val wires = mutableListOf<Int>()
            do {
                wires += readWireReference(qubits).takeUnless { it.wholeArray }?.wires?.singleOrNull()
                    ?: fail("Use individual qubits in a Qubitica gate directive")
            } while (take(","))
            val marked = if (current.line == start.line && take("marked")) readExtensionList(4096) { integer() } else emptyList()
            val axis = if (current.line == start.line && take("axis")) readExtensionList(256) {
                val real = expression()
                expect(",")
                ComplexStateValue(real, expression())
            } else emptyList()
            val condition = if (current.line == start.line && take("if")) readCondition() else null
            if (tokens[position - 1].line != start.line || (current.value.isNotEmpty() && current.line == start.line)) {
                throw QasmException(start.line, "A Qubitica gate directive must occupy one line")
            }
            val controls = wires.take(controlCount)
            val targets = wires.drop(controlCount)
            if (targets.isEmpty()) throw QasmException(start.line, "Expected a target qubit")
            val namedControls = if (gate.usesSecondControl) 2 else if (gate.usesControl) 1 else 0
            val namedTargets = if (gate.usesSecondTarget) 2 else 1
            val step = CircuitStep(
                gate = gate, target = targets.first(), control = controls.firstOrNull(),
                angleRadians = angles.firstOrNull(), secondTarget = targets.getOrNull(1).takeIf { gate.usesSecondTarget },
                condition = condition, secondControl = controls.getOrNull(1).takeIf { gate.usesSecondControl },
                additionalTargets = targets.drop(namedTargets), additionalControls = controls.drop(namedControls),
                additionalAngles = angles.drop(1), markedInputs = marked, reflectionAxis = axis
            )
            try {
                step.validate(quantumWidth, classicalWidth)
            } catch (_: IllegalArgumentException) {
                throw QasmException(start.line, "Invalid operands or parameters for '$id'")
            }
            return step
        }

        private fun <T> readExtensionList(limit: Int, item: () -> T): List<T> {
            expect("(")
            if (take(")")) return emptyList()
            val values = mutableListOf<T>()
            do {
                if (values.size == limit) fail("Too many values in Qubitica gate directive")
                values += item()
            } while (take(","))
            expect(")")
            return values
        }

        private fun expression(depth: Int = 0): Double {
            var result = product(depth)
            while (true) {
                result = when {
                    take("+") -> result + product(depth)
                    take("-") -> result - product(depth)
                    else -> return result
                }
            }
        }

        private fun product(depth: Int): Double {
            var result = atom(depth)
            while (true) {
                result = when {
                    take("*") -> result * atom(depth)
                    take("/") -> result / atom(depth)
                    else -> return result
                }
            }
        }

        private fun atom(depth: Int): Double {
            if (depth >= 32) fail("Angle expression is nested too deeply")
            return when {
                take("+") -> atom(depth + 1)
                take("-") -> -atom(depth + 1)
                take("(") -> expression(depth + 1).also { expect(")") }
                take("pi") || take("π") -> PI
                take("tau") || take("τ") -> 2 * PI
                take("euler") || take("ℇ") -> E
                else -> (current.value.toDoubleOrNull() ?: fail("Expected a number or angle constant")).also { position++ }
            }
        }

        private fun readWires(registers: Map<String, Register>): List<Int> = readWireReference(registers).wires

        private fun readWireReference(registers: Map<String, Register>): WireReference {
            val start = current
            val name = identifier()
            val register = registers[name] ?: throw QasmException(start.line, "Unknown register '$name'")
            if (!take("[")) {
                return WireReference((register.offset until register.offset + register.width).toList(), register.indexed)
            }
            if (!register.indexed) fail("Scalar register '$name' cannot be indexed")
            val index = integer()
            if (index !in 0 until register.width) fail("Index is outside register '$name'")
            expect("]")
            return WireReference(listOf(register.offset + index), false)
        }

        private fun integer(): Int {
            val value = current.value.toIntOrNull() ?: fail("Expected a whole number")
            position++
            return value
        }

        private fun identifier(): String {
            val value = current.value
            if (!value.matches(Regex("[A-Za-z_][A-Za-z_0-9]*"))) fail("Expected an identifier")
            position++
            return value
        }

        private fun take(value: String): Boolean {
            if (current.value != value) return false
            position++
            return true
        }

        private fun expect(value: String) {
            if (!take(value)) fail("Expected '$value'")
        }

        private fun fail(message: String): Nothing = throw QasmException(current.line, message)
    }
}
