package com.kdei.qubitica

import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.semantics.SemanticsProperties
import androidx.compose.ui.test.SemanticsMatcher
import androidx.compose.ui.test.assert
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performSemanticsAction
import androidx.test.ext.junit.runners.AndroidJUnit4
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class WorkshopAppearanceTest {
    @get:Rule val compose = createAndroidComposeRule<MainActivity>()

    @Test
    fun appearanceCanSwitchAndSurvivesRecreation() {
        val preferences = compose.activity.getSharedPreferences("workshop_appearance", 0)
        val original = preferences.getString("appearance", null)
        try {
            appearance().performSemanticsAction(SemanticsActions.OnLongClick)
            assertMode("System")
            val systemDark = compose.activity.resources.configuration.uiMode and
                android.content.res.Configuration.UI_MODE_NIGHT_MASK == android.content.res.Configuration.UI_MODE_NIGHT_YES
            appearance().performClick()
            assertMode(if (systemDark) "Light" else "Dark")
            compose.activityRule.scenario.recreate()
            assertMode(if (systemDark) "Light" else "Dark")
            appearance().performClick()
            assertMode(if (systemDark) "Dark" else "Light")
            compose.onNodeWithText("Close").assertDoesNotExist()
            appearance().performSemanticsAction(SemanticsActions.OnLongClick)
            assertMode("System")
        } finally {
            preferences.edit().putString("appearance", original).apply()
        }
    }

    private fun appearance() = compose.onNodeWithContentDescription("Appearance")

    private fun assertMode(label: String) {
        appearance().assert(SemanticsMatcher.expectValue(SemanticsProperties.StateDescription, label))
    }
}
