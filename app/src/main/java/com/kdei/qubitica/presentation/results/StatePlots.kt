package com.kdei.qubitica

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.drawText
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import java.util.Locale
import kotlin.math.*

internal enum class ResultView(val title: String) {
    MEASUREMENTS("Measurement results"),
    VALUES("Values"),
    Q_SPHERE("Q-sphere"),
    BLOCH("Bloch sphere"),
    PHASES("Phases")
}

@Composable
internal fun ResultViewSelector(selected: ResultView, onSelect: (ResultView) -> Unit) {
    FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        ResultView.entries.forEach { item ->
            FilterChip(selected = selected == item, onClick = { onSelect(item) }, label = { Text(item.title) })
        }
    }
}

@Composable
internal fun StatePlot(state: QuantumStateData, view: ResultView) {
    when (view) {
        ResultView.Q_SPHERE -> {
            if (state.kind == QuantumStateKind.VECTOR) QSphere(remember(state) { basisPoints(state) })
            else Text("Q-sphere requires a state vector. Use Bloch sphere to view individual qubits in this density matrix.")
        }
        ResultView.BLOCH -> BlochSphere(state)
        ResultView.PHASES -> PhasePlot(state)
        ResultView.MEASUREMENTS, ResultView.VALUES -> Unit
    }
}

private fun phaseColor(phase: Double): Color = Color.hsv((phase * 180 / PI).toFloat().coerceIn(0f, 360f), .68f, .95f)
private fun decimal(value: Double) = String.format(Locale.ROOT, "%.3f", if (abs(value) < .0005) 0.0 else value)
private fun degrees(value: Double) = "${decimal(value * 180 / PI)}°"

@Composable
private fun PhaseLegend() {
    Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
        for (angle in listOf(0, 90, 180, 270)) {
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(3.dp)) {
                Box(Modifier.size(9.dp).background(phaseColor(angle * PI / 180), CircleShape))
                Text("$angle°", style = MaterialTheme.typography.labelSmall)
            }
        }
    }
}

@Composable
private fun PhasePlot(state: QuantumStateData) {
    val vector = state.kind == QuantumStateKind.VECTOR
    val points = remember(state) {
        if (vector) basisPoints(state).map { Triple("|${it.label}⟩", it.probability, it.phase) }
        else coherences(state).map {
            val row = it.row.toString(2).padStart(state.qubits, '0')
            val column = it.column.toString(2).padStart(state.qubits, '0')
            Triple("⟨$row|ρ|$column⟩", it.magnitude, it.phase)
        }
    }
    Text(if (vector) "Relative phase. The largest amplitude sets 0°. Bar length shows probability."
         else "Coherence phase. Bars show the magnitudes of upper-triangle density-matrix entries.")
    PhaseLegend()
    if (points.isEmpty()) Text("No nonzero coherences in this basis.")
    Column(Modifier.heightIn(max = 300.dp).verticalScroll(rememberScrollState())) {
        points.forEach { (label, magnitude, angle) ->
            Row(Modifier.fillMaxWidth().padding(vertical = 4.dp), verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Text(label, Modifier.weight(2f), style = MaterialTheme.typography.labelMedium)
                LinearProgressIndicator(
                    progress = { magnitude.toFloat().coerceIn(0f, 1f) },
                    modifier = Modifier.weight(2f), color = phaseColor(angle)
                )
                Text(degrees(angle), style = MaterialTheme.typography.labelMedium)
            }
        }
    }
}

private fun project(point: Point3, center: Offset, radius: Float): Offset {
    val horizontal = .866 * point.x - .5 * point.y
    val vertical = -.22 * point.x - .38 * point.y + .899 * point.z
    return center + Offset(horizontal.toFloat(), -vertical.toFloat()) * radius
}

private fun sphereRadius(width: Float, height: Float) = min(width, height) * .42f

private fun androidx.compose.ui.graphics.drawscope.DrawScope.drawSphere(grid: Color) {
    val radius = sphereRadius(size.width, size.height)
    drawCircle(grid, radius, center, style = Stroke(1.dp.toPx()))
    repeat(3) { ring ->
        val z = (ring - 1) * .5
        val r = sqrt(1 - z * z)
        fun point(i: Int): Offset {
            val a = i * 2 * PI / 48
            return project(Point3(r * cos(a), r * sin(a), z), center, radius)
        }
        for (i in 0 until 48) drawLine(grid, point(i), point(i + 1), strokeWidth = 1.dp.toPx())
    }
}

@Composable
private fun QSphere(points: List<BasisPoint>) {
    var selected by remember(points) { mutableStateOf(points.maxByOrNull { it.probability }) }
    val probabilityColor = VisualizationColors.Probability
    val grid = VisualizationColors.SphereConnections
    val focus = MaterialTheme.colorScheme.onSurface
    Text("Point area shows probability. Outline color shows relative phase. Tap a point for its values.")
    PhaseLegend()
    Canvas(Modifier.fillMaxWidth().height(220.dp)
        .semantics { contentDescription = "Q-sphere showing ${points.size} occupied basis states" }
        .pointerInput(points) {
            detectTapGestures { tap ->
                val center = Offset(size.width / 2f, size.height / 2f)
                val radius = sphereRadius(size.width.toFloat(), size.height.toFloat())
                val nearest = points.minByOrNull { (project(it.point, center, radius) - tap).getDistance() }
                if (nearest != null && (project(nearest.point, center, radius) - tap).getDistance() < 24.dp.toPx()) {
                    selected = nearest
                }
            }
        }) {
        drawSphere(grid)
        val radius = sphereRadius(size.width, size.height)
        points.forEach { point ->
            val at = project(point.point, center, radius)
            val marker = max(2.dp.toPx(), 16.dp.toPx() * sqrt(point.probability).toFloat())
            drawCircle(probabilityColor, marker, at)
            drawCircle(phaseColor(point.phase), marker, at, style = Stroke(2.dp.toPx()))
            if (point == selected) drawCircle(focus, marker + 2.dp.toPx(), at, style = Stroke(1.dp.toPx()))
        }
    }
    selected?.let { point ->
        Choice("Basis |${point.label}⟩", points, true, { "|${it.label}⟩" }) { selected = it }
    }
    selected?.let { Text("|${it.label}⟩ · ${decimal(100 * it.probability)}% · ${degrees(it.phase)}") }
}

@Composable
private fun BlochSphere(state: QuantumStateData) {
    var wire by remember(state) { mutableIntStateOf(0) }
    val vector = remember(state, wire) { blochPoint(state, wire) }
    val labelColor = MaterialTheme.colorScheme.onSurface
    val labels = rememberTextMeasurer()
    val color = VisualizationColors.Vector
    val sphereSurface = VisualizationColors.SphereSurface
    val sphereConnections = VisualizationColors.SphereConnections
    val xAxis = VisualizationColors.XAxis
    val yAxis = VisualizationColors.YAxis
    val zAxis = VisualizationColors.ZAxis
    Text("One reduced qubit at a time. Mixed qubits can appear inside the sphere.")
    FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        repeat(state.qubits) { index ->
            val label = "q${state.retained.getOrElse(index) { index }}"
            FilterChip(selected = wire == index, onClick = { wire = index }, label = { Text(label) })
        }
    }
    val coordinates = "X ${decimal(vector.x)} · Y ${decimal(vector.y)} · Z ${decimal(vector.z)}"
    Canvas(Modifier.fillMaxWidth().height(210.dp).semantics {
        contentDescription = "Bloch sphere. $coordinates"
    }) {
        val radius = sphereRadius(size.width, size.height)
        drawCircle(sphereSurface.copy(alpha = 0.45f), radius, center)
        drawSphere(sphereConnections)
        for ((label, direction) in listOf(
            "X" to Point3(1.0, 0.0, 0.0), "Y" to Point3(0.0, 1.0, 0.0), "Z" to Point3(0.0, 0.0, 1.0)
        )) {
            val axis = when (label) {
                "X" -> xAxis
                "Y" -> yAxis
                else -> zAxis
            }
            drawLine(axis, project(Point3(-direction.x, -direction.y, -direction.z), center, radius),
                project(direction, center, radius), 1.dp.toPx())
            val text = labels.measure(label, style = TextStyle(fontSize = 11.sp, color = labelColor))
            val position = project(direction, center, radius + 14.dp.toPx())
            drawText(text, topLeft = position - Offset(text.size.width / 2f, text.size.height / 2f))
        }
        val tip = project(vector, center, radius)
        drawLine(color, center, tip, 3.dp.toPx(), StrokeCap.Round)
        drawCircle(color, 5.dp.toPx(), tip)
    }
    Text(coordinates)
}

