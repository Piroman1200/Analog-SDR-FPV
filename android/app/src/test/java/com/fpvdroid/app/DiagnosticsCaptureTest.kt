package com.fpvdroid.app

import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class DiagnosticsCaptureTest {
    @Test
    fun captureBeginsOnlyAtExplicitTriggerAndContainsNextTenSeconds() {
        val capture = DiagnosticsCapture()
        assertFalse(capture.record(50, """{"old":true}""", "{}"))
        assertTrue(capture.begin(100))
        assertFalse(capture.record(99, """{"before":true}""", "{}"))
        assertTrue(capture.record(100, """{"n":0}""", """{"refresh_hz":60}"""))
        assertTrue(capture.record(5_000_000_100L, """{"n":1}""", "{}"))
        assertTrue(capture.record(10_000_000_100L, """{"n":2}""", "{}"))
        assertFalse(capture.record(10_000_000_101L, """{"after":true}""", "{}"))

        val snapshot = capture.finish(10_000_000_100L)
        assertNotNull(snapshot)
        snapshot!!
        assertEquals(100L, snapshot.startElapsedRealtimeNs)
        assertEquals(10_000_000_100L, snapshot.endElapsedRealtimeNs)
        assertEquals(3, snapshot.sampleCount)
        val rows = snapshot.telemetryJsonl.trim().lines()
        assertEquals(3, rows.size)
        assertEquals(0L, JSONObject(rows.first()).getLong("elapsed_realtime_ns") - 100L)
        assertFalse(snapshot.telemetryJsonl.contains("old"))
        assertFalse(snapshot.telemetryJsonl.contains("before"))
        assertFalse(snapshot.telemetryJsonl.contains("after"))
    }

    @Test
    fun captureHasNoPreTriggerRollingHistoryAndCannotBeStartedTwice() {
        val capture = DiagnosticsCapture()
        assertTrue(capture.record(1, """{"n":1}""", "{}").not())
        assertTrue(capture.begin(2))
        assertFalse(capture.begin(3))
        assertEquals(0, capture.sampleCount())
        assertNull(capture.finish(2)?.takeIf { it.sampleCount > 0 })
    }

    @Test
    fun rejectsMalformedJsonAndOutOfOrderSamples() {
        val capture = DiagnosticsCapture()
        assertTrue(capture.begin(1_000))
        assertFalse(capture.record(1_100, "not json", "{}"))
        assertTrue(capture.record(1_200, """{"mode":"watch"}""", "{}"))
        assertFalse(capture.record(1_150, """{"mode":"idle"}""", "{}"))
        assertEquals(1, capture.finish(1_300)?.sampleCount)
    }

    @Test
    fun sampleCapacityIsBoundedAndDropsAreReported() {
        val capture = DiagnosticsCapture(durationNanos = 100_000, maxSamples = 3)
        assertTrue(capture.begin(1))
        for (i in 1L..4L) capture.record(i + 1, """{"n":$i}""", "{}")
        assertEquals(3, capture.sampleCount())
        assertEquals(1L, capture.finish(10)?.droppedSamples)
    }
}
