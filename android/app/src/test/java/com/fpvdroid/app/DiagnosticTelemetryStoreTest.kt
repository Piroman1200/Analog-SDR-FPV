package com.fpvdroid.app

import android.content.Context
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config
import java.io.File

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class DiagnosticTelemetryStoreTest {
    @Test
    fun savesAndVerifiesTheCompletedSnapshotInAppPrivateInternalStorage() {
        val context = RuntimeEnvironment.getApplication() as Context
        val directory = File(context.filesDir, "diagnostics")
        directory.deleteRecursively()
        val telemetry = buildString {
            repeat(128) { index ->
                append("""{"elapsed_realtime_ns":$index,"status":{"sample":$index},"latency":{}}""")
                append('\n')
            }
        }
        val snapshot = DiagnosticsCapture.Snapshot(
            startElapsedRealtimeNs = 1L,
            endElapsedRealtimeNs = 10_000_000_001L,
            startWallClockMs = 1_798_000_000_123L,
            endWallClockMs = 1_798_000_010_123L,
            telemetryJsonl = telemetry,
            sampleCount = 128,
            droppedSamples = 0,
        )

        val relativePath = DiagnosticTelemetryStore.save(context, snapshot)
        val saved = File(context.filesDir, relativePath.removePrefix("files/"))

        assertTrue(relativePath.startsWith("files/diagnostics/"))
        assertTrue(saved.isFile)
        assertEquals(telemetry, saved.readText(Charsets.UTF_8))
        assertEquals(128, saved.readLines().size)
        directory.deleteRecursively()
    }
}
