package com.kdei.qubitica

import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import java.io.File
import java.util.UUID
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.async
import kotlinx.coroutines.awaitAll
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class LocalLibraryReliabilityTest {
    @Test
    fun concurrentUnicodeSavesPreserveEveryDocument() = withLibrary { directory ->
        val titles = (1..16).map { "量子回路 α–$it" }
        val saves = titles.map { title ->
            async(Dispatchers.IO) {
                LocalCircuitRepository(directory).save(null, CircuitDocument.bellPair().copy(title = title))
            }
        }.awaitAll()
        assertEquals(titles.size, saves.map { it.id }.toSet().size)
        assertEquals(titles.toSet(), LocalCircuitRepository(directory).list().map { it.document.title }.toSet())
    }

    @Test
    fun incompleteAtomicWriteLeavesPreviousLibraryReadable() = withLibrary { directory ->
        val saved = LocalCircuitRepository(directory).save(null, CircuitDocument.bellPair())
        File(directory, "circuits.json.new").writeText("{\"version\":2")
        assertEquals(listOf(saved), LocalCircuitRepository(directory).list())
    }

    @Test
    fun corruptAndUnsupportedLibrariesArePreservedOnSaveFailure() = withLibrary { directory ->
        val file = File(directory, "circuits.json")
        for (contents in listOf("{", """{"version":999,"circuits":[]}""")) {
            file.writeText(contents)
            val attempt = runCatching {
                LocalCircuitRepository(directory).save(null, CircuitDocument.bellPair())
            }
            assertTrue(attempt.isFailure)
            assertEquals(contents, file.readText())
        }
    }

    private fun withLibrary(test: suspend kotlinx.coroutines.CoroutineScope.(File) -> Unit) = runBlocking {
        val cache = InstrumentationRegistry.getInstrumentation().targetContext.cacheDir
        val directory = File(cache, "local-reliability-${UUID.randomUUID()}")
        check(directory.mkdir())
        try {
            test(directory)
        } finally {
            directory.deleteRecursively()
        }
    }
}
