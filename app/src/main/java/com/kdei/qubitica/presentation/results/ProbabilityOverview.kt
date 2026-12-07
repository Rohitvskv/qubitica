package com.kdei.qubitica

import androidx.compose.foundation.background
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import java.text.NumberFormat

@Composable
internal fun ProbabilityOverview(counts: Map<String, Int>, exact: Map<String, Double>, shots: Int) {
    val probabilities = exact.ifEmpty { counts.mapValues { (_, count) -> count.toDouble() / shots } }
    val outcomes = probabilities.entries.sortedByDescending { it.value }.take(8).sortedBy { it.key }
    if (outcomes.isEmpty()) return

    val percent = NumberFormat.getPercentInstance().apply { maximumFractionDigits = 1 }
    val title = if (exact.isEmpty()) "Sampled probabilities" else "Exact probabilities"
    Text(
        if (outcomes.size < probabilities.size) "$title · Top ${outcomes.size} outcomes" else title,
        style = MaterialTheme.typography.titleSmall
    )
    Row(
        Modifier.fillMaxWidth().horizontalScroll(rememberScrollState()),
        horizontalArrangement = Arrangement.spacedBy(10.dp)
    ) {
        outcomes.forEach { (bits, probability) ->
            Column(horizontalAlignment = Alignment.CenterHorizontally) {
                Text(percent.format(probability), color = VisualizationColors.Labels, style = MaterialTheme.typography.labelMedium)
                Box(
                    Modifier.width(40.dp).height(78.dp)
                        .background(ApplicationColors.Divider, RoundedCornerShape(6.dp)),
                    contentAlignment = Alignment.BottomCenter
                ) {
                    Box(
                        Modifier.fillMaxWidth().fillMaxHeight(probability.toFloat().coerceIn(0f, 1f))
                            .background(
                                VisualizationColors.Probability,
                                RoundedCornerShape(topStart = 6.dp, topEnd = 6.dp)
                            )
                    )
                }
                Text("0b$bits", color = VisualizationColors.Labels, style = MaterialTheme.typography.labelSmall)
            }
        }
    }
}
