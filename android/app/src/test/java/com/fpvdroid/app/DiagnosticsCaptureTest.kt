package com.fpvdroid.app

import android.app.Activity
import android.content.Context
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.IOException
import java.io.File
import java.util.zip.CRC32
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicInteger
import java.util.concurrent.atomic.AtomicLong

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class DiagnosticsCaptureTest {
    @Test
    fun captureBeginsOnlyAtExplicitTriggerAndContainsNextFiveSeconds() {
        val capture = DiagnosticsCapture()
        assertFalse(capture.record(50, """{"old":true}""", "{}"))
        assertTrue(capture.begin(100))
        assertFalse(capture.record(99, """{"before":true}""", "{}"))
        assertTrue(capture.record(100, """{"n":0}""", """{"refresh_hz":60}"""))
        assertTrue(capture.record(2_500_000_100L, """{"n":1}""", "{}"))
        assertTrue(capture.record(5_000_000_100L, """{"n":2}""", "{}"))
        assertFalse(capture.record(5_000_000_101L, """{"after":true}""", "{}"))

        val snapshot = capture.finish(5_000_000_100L)
        assertNotNull(snapshot)
        snapshot!!
        assertEquals(100L, snapshot.startElapsedRealtimeNs)
        assertEquals(5_000_000_100L, snapshot.endElapsedRealtimeNs)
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
        assertTrue("malformed source data is retained rather than silently discarded",
            capture.record(1_100, "not json", "{}"))
        assertTrue(capture.record(1_200, """{"mode":"watch"}""", "{}"))
        assertFalse(capture.record(1_150, """{"mode":"idle"}""", "{}"))
        val snapshot = capture.finish(1_300)!!
        assertEquals(2, snapshot.sampleCount)
        val malformed = JSONObject(snapshot.telemetryJsonl.trim().lines().first())
            .getJSONObject("status")
        assertEquals("not json", malformed.getString("_raw_unparsed_json"))
    }

    @Test
    fun recordsTelemetryPollFailuresInTheSameInMemorySnapshot() {
        val capture = DiagnosticsCapture(durationNanos = 100_000)
        assertTrue(capture.begin(1))
        assertTrue(capture.recordFailure(2, IllegalStateException("status unavailable")))
        val snapshot = capture.finish(3)!!
        assertEquals(1, snapshot.sampleCount)
        val row = JSONObject(snapshot.telemetryJsonl.trim())
        assertEquals("telemetry_sample_error", row.getString("event"))
        assertTrue(row.getString("error").contains("status unavailable"))
    }

    @Test
    fun retainsEverySampleInMemoryBeyondTheFormer64SampleLimit() {
        val capture = DiagnosticsCapture(durationNanos = 100_000)
        assertTrue(capture.begin(1))
        for (i in 1L..256L) {
            assertTrue(capture.record(i + 1, """{"n":$i}""", """{"sample":$i}"""))
        }
        assertEquals(256, capture.sampleCount())
        val snapshot = capture.finish(257)!!
        assertEquals(256, snapshot.sampleCount)
        assertEquals(0L, snapshot.droppedSamples)
        val rows = snapshot.telemetryJsonl.trim().lines()
        assertEquals(256, rows.size)
        assertEquals(1L, JSONObject(rows.first()).getJSONObject("status").getLong("n"))
    }

    @Test
    fun byteBudgetCaptureHasNoFixedDurationAndRecordsMeasuredEarlyStop() {
        val capture = DiagnosticsCapture(durationNanos = null)
        assertTrue(capture.begin(1_000L))
        assertTrue(capture.record(2_000L, """{"mode":"watch"}""", "{}"))
        assertTrue(capture.recordFailure(3_000L, IllegalStateException("temporary poll failure")))
        assertTrue(capture.isActive(60_000_000_000L))

        val snapshot = capture.finish(
            3_000_000_000L,
            mode = DiagnosticCaptureMode.TWENTY_FOUR_MIB,
            stopReason = "byte_budget",
        )!!
        assertEquals(1_000L, snapshot.startElapsedRealtimeNs)
        assertEquals(3_000_000_000L, snapshot.endElapsedRealtimeNs)
        assertEquals(2_999_999_000L, snapshot.endElapsedRealtimeNs - snapshot.startElapsedRealtimeNs)
        assertEquals(DiagnosticCaptureMode.TWENTY_FOUR_MIB, snapshot.mode)
        assertEquals("byte_budget", snapshot.stopReason)
        assertEquals(2, snapshot.sampleCount)
        assertEquals(2, snapshot.telemetryJsonl.trim().lines().size)
    }

    @Test
    fun byteBudgetCaptureCanFinishEarlyWhenInputStalls() {
        val capture = DiagnosticsCapture(durationNanos = null)
        assertTrue(capture.begin(10L))
        assertTrue(capture.record(20L, "{}", "{}"))
        val snapshot = capture.finish(
            1_000_000_020L,
            mode = DiagnosticCaptureMode.TWENTY_FOUR_MIB,
            stopReason = "input_stalled",
        )!!
        assertEquals("input_stalled", snapshot.stopReason)
        assertEquals(1_000_000_010L, snapshot.endElapsedRealtimeNs - snapshot.startElapsedRealtimeNs)
    }

    @Test
    fun timeModeFinishNeverExtendsPastDeadlineWhenWorkerPollIsDelayed() {
        val capture = DiagnosticsCapture(durationNanos = 5_000L)
        assertTrue(capture.begin(100L))
        assertTrue(capture.record(200L, "{}", "{}"))
        val snapshot = capture.finish(50_000L)!!
        assertEquals(5_100L, snapshot.endElapsedRealtimeNs)
    }

    @Test
    fun oversizedRawSampleIsRejectedBeforeJsonParsingAndCounted() {
        val capture = DiagnosticsCapture(durationNanos = null, maxTelemetryBytes = 1024 * 1024)
        assertTrue(capture.begin(1L))

        // 70 KiB exceeds the 1 MiB budget's conservative 1/16 input allowance.
        val oversized = "x".repeat(70 * 1024)
        assertFalse(capture.record(2L, oversized, "{}", "{}"))

        val snapshot = capture.finish(3L)!!
        assertEquals(0, snapshot.sampleCount)
        assertEquals(1L, snapshot.droppedSamples)
        assertTrue(snapshot.telemetryJsonl.isEmpty())
    }

    @Test
    fun oversizedFailureMessageIsRejectedBeforeSerializationAndCounted() {
        val capture = DiagnosticsCapture(durationNanos = null, maxTelemetryBytes = 1024 * 1024)
        assertTrue(capture.begin(1L))

        val failure = IllegalStateException("x".repeat(70 * 1024))
        assertFalse(capture.recordFailure(2L, failure))

        val snapshot = capture.finish(3L)!!
        assertEquals(0, snapshot.sampleCount)
        assertEquals(1L, snapshot.droppedSamples)
        assertTrue(snapshot.telemetryJsonl.isEmpty())
    }

}


@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class DiagnosticZipArchiveTest {
    @Test
    fun writesAllExpectedEntriesAndVerifierReadsThemToCompletion() {
        val telemetry = """{"elapsed_realtime_ns":123}""".toByteArray()
        val dongle = byteArrayOf(0, 1, 2, 3, -1)
        val readme = "diagnostic readme".toByteArray()
        val manifest = manifestFor(telemetry, dongle, readme)
        val output = ByteArrayOutputStream()

        DiagnosticZipArchive.write(output, manifest, telemetry, dongle, readme)
        DiagnosticZipArchive.verify(ByteArrayInputStream(output.toByteArray()))

        val entries = linkedMapOf<String, ByteArray>()
        java.util.zip.ZipInputStream(ByteArrayInputStream(output.toByteArray())).use { zip ->
            while (true) {
                val entry = zip.nextEntry ?: break
                entries[entry.name] = zip.readBytes()
            }
        }
        assertEquals(setOf("manifest.json", "telemetry.jsonl", "dongle-output.bin", "README.txt"), entries.keys)
        assertTrue(manifest.contentEquals(entries.getValue("manifest.json")))
        assertTrue(telemetry.contentEquals(entries.getValue("telemetry.jsonl")))
        assertTrue(dongle.contentEquals(entries.getValue("dongle-output.bin")))
        assertTrue(readme.contentEquals(entries.getValue("README.txt")))
    }

    @Test
    fun streamsRawCaptureFileIntoArchiveWithoutMaterializingItAsAByteArray() {
        val telemetry = """{"elapsed_realtime_ns":123}""".toByteArray()
        val dongle = ByteArray(256 * 1024) { (it and 0xff).toByte() }
        val readme = "diagnostic readme".toByteArray()
        val rawFile = File.createTempFile("diagnostic-raw", ".bin")
        try {
            rawFile.writeBytes(dongle)
            val manifest = manifestFor(telemetry, dongle, readme)
            val output = ByteArrayOutputStream()
            DiagnosticZipArchive.write(output, manifest, telemetry, rawFile, readme)
            DiagnosticZipArchive.verify(ByteArrayInputStream(output.toByteArray()))
            var rawEntryMethod = -1
            val extracted = java.util.zip.ZipInputStream(ByteArrayInputStream(output.toByteArray())).use { zip ->
                while (true) {
                    val entry = zip.nextEntry ?: throw AssertionError("raw capture entry is missing")
                    if (entry.name == "dongle-output.bin") {
                        rawEntryMethod = entry.method
                        break
                    }
                }
                zip.readBytes()
            }
            assertEquals("large raw IQ must be stored verbatim, not deflated", ZipEntry.STORED, rawEntryMethod)
            assertTrue(dongle.contentEquals(extracted))
        } finally {
            rawFile.delete()
        }
    }

    @Test
    fun rejectsManifestWithIncorrectEntrySizes() {
        val telemetry = "telemetry".toByteArray()
        val dongle = byteArrayOf(1, 2, 3)
        val readme = "readme".toByteArray()
        val files = JSONObject()
            .put("manifest.json", 1)
            .put("telemetry.jsonl", telemetry.size)
            .put("dongle-output.bin", dongle.size)
            .put("README.txt", readme.size)
        val manifest = JSONObject().put("schema", "fpvdroid.diagnostic.v1").put("files", files)
        val output = ByteArrayOutputStream()
        DiagnosticZipArchive.write(
            output, manifest.toString().toByteArray(), telemetry, dongle, readme,
        )
        assertThrows(IOException::class.java) {
            DiagnosticZipArchive.verify(ByteArrayInputStream(output.toByteArray()))
        }
    }

    private fun manifestFor(telemetry: ByteArray, dongle: ByteArray, readme: ByteArray): ByteArray {
        val files = JSONObject()
            .put("manifest.json", 0)
            .put("telemetry.jsonl", telemetry.size)
            .put("dongle-output.bin", dongle.size)
            .put("README.txt", readme.size)
        val manifest = JSONObject().put("schema", "fpvdroid.diagnostic.v1").put("files", files)
        var bytes = manifest.toString().toByteArray()
        repeat(8) {
            files.put("manifest.json", bytes.size)
            val updated = manifest.toString().toByteArray()
            bytes = updated
        }
        check(files.optInt("manifest.json") == bytes.size) { "manifest size did not stabilize" }
        return bytes
    }

    @Test
    fun rejectsMissingAndUnexpectedEntries() {
        fun archive(vararg names: String): ByteArray {
            val output = ByteArrayOutputStream()
            ZipOutputStream(output).use { zip ->
                names.forEachIndexed { index, name ->
                    zip.putNextEntry(ZipEntry(name))
                    zip.write(index)
                    zip.closeEntry()
                }
            }
            return output.toByteArray()
        }

        assertThrows(IOException::class.java) {
            DiagnosticZipArchive.verify(ByteArrayInputStream(archive("manifest.json")))
        }
        assertThrows(IOException::class.java) {
            DiagnosticZipArchive.verify(ByteArrayInputStream(archive(
                "manifest.json", "telemetry.jsonl", "dongle-output.bin", "README.txt", "extra.txt",
            )))
        }
    }

    @Test
    fun rejectsCorruptEntryCrc() {
        val bytes = "crc-protected-data".toByteArray()
        val crc = CRC32().apply { update(bytes) }.value
        val output = ByteArrayOutputStream()
        ZipOutputStream(output).use { zip ->
            val entry = ZipEntry("manifest.json").apply {
                method = ZipEntry.STORED
                size = bytes.size.toLong()
                compressedSize = bytes.size.toLong()
                this.crc = crc
            }
            zip.putNextEntry(entry)
            zip.write(bytes)
            zip.closeEntry()
        }
        val corrupted = output.toByteArray()
        val index = corrupted.indices.firstOrNull { start ->
            start + bytes.size <= corrupted.size && bytes.indices.all { offset ->
                corrupted[start + offset] == bytes[offset]
            }
        } ?: -1
        assertTrue("stored payload must be present in archive", index >= 0)
        corrupted[index] = (corrupted[index].toInt() xor 0x01).toByte()
        assertThrows(java.util.zip.ZipException::class.java) {
            DiagnosticZipArchive.verify(ByteArrayInputStream(corrupted))
        }
    }

    @Test
    fun pendingArchiveIsDeletedWhenWritingOrPublishingFails() {
        var deletions = 0
        assertThrows(IOException::class.java) {
            DiagnosticArchiveTransaction.publish<String>(
                writeAndVerify = { throw IOException("write failed") },
                publish = { true },
                deletePending = { deletions++ },
            )
        }
        assertEquals(1, deletions)

        assertThrows(IOException::class.java) {
            DiagnosticArchiveTransaction.publish(
                writeAndVerify = { "archive.zip" },
                publish = { false },
                deletePending = { deletions++ },
            )
        }
        assertEquals(2, deletions)
    }

    @Test
    fun successfulPublishKeepsArchiveAndPrunesOnlyBeyondRetentionLimit() {
        var deletions = 0
        val result = DiagnosticArchiveTransaction.publish(
            writeAndVerify = { "archive.zip" },
            publish = { true },
            deletePending = { deletions++ },
        )
        assertEquals("archive.zip", result)
        assertEquals(0, deletions)
        assertEquals(listOf(2L, 1L), DiagnosticArchiveTransaction.idsToDelete((12L downTo 1L).toList(), 10))
        assertEquals(emptyList<Long>(), DiagnosticArchiveTransaction.idsToDelete(listOf(3L, 2L), 10))
    }

    private fun <T : Throwable> assertThrows(type: Class<T>, block: () -> Unit) {
        try {
            block()
            throw AssertionError("Expected ${type.simpleName}")
        } catch (failure: Throwable) {
            if (!type.isInstance(failure)) throw failure
        }
    }
    @Test
    fun productionTelemetryBudgetReservesSpaceForFinalSummaryWithinFortyMiB() {
        assertEquals(40 * 1024 * 1024, DiagnosticsCapture.MAX_TELEMETRY_BYTES)
        assertEquals(
            DiagnosticsCapture.MAX_TELEMETRY_BYTES - DiagnosticsCapture.TELEMETRY_SUMMARY_RESERVE_BYTES,
            DiagnosticsCapture.MAX_SAMPLE_TELEMETRY_BYTES,
        )
        assertTrue(DiagnosticsCapture.TELEMETRY_SUMMARY_RESERVE_BYTES >= 64 * 1024)
    }

    @Test
    fun telemetryBufferStopsAtConfiguredByteLimitAndReportsDroppedSamples() {
        val capture = DiagnosticsCapture(durationNanos = null, maxTelemetryBytes = 256)
        assertTrue(capture.begin(1))
        assertTrue(capture.record(2, """{"n":1}""", "{}"))
        assertTrue(capture.record(3, """{"n":2}""", "{}"))
        val acceptedBytes = capture.finish(4)!!.telemetryJsonl.toByteArray(Charsets.UTF_8).size
        assertTrue(acceptedBytes <= 256)

        val bounded = DiagnosticsCapture(durationNanos = null, maxTelemetryBytes = 256)
        assertTrue(bounded.begin(1))
        var timestamp = 2L
        while (bounded.record(timestamp, """{"padding":"xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx"}""", "{}")) {
            timestamp++
        }
        assertFalse(bounded.record(timestamp + 1, """{"n":"after-limit"}""", "{}"))
        val snapshot = bounded.finish(timestamp + 2)!!
        assertTrue(snapshot.telemetryJsonl.toByteArray(Charsets.UTF_8).size <= 256)
        assertTrue(snapshot.droppedSamples >= 2L)
        assertFalse(snapshot.telemetryJsonl.contains("after-limit"))
    }

}


@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class DiagnosticsSessionLifecycleTest {
    @Test
    fun activityRecreationCannotStartOrReplaceAnActiveNativeCapture() {
        val context: Context = org.robolectric.RuntimeEnvironment.getApplication()
        val firstActivity = org.robolectric.Robolectric.buildActivity(Activity::class.java).setup().get()
        val recreatedActivity = org.robolectric.Robolectric.buildActivity(Activity::class.java).setup().get()
        val starts = AtomicInteger()
        val finishes = AtomicInteger()
        val publishes = AtomicInteger()
        val completed = CountDownLatch(1)
        // Robolectric keeps Android elapsed realtime fixed on a HandlerThread; advance a
        // monotonic test clock so the worker can reach the five-second completion path.
        val testClock = AtomicLong(1_000_000_000L)

        DiagnosticsSession.attach(firstActivity)
        assertTrue(DiagnosticsSession.start(
            context = context,
            diagnosticStart = { starts.incrementAndGet(); "ok" },
            status = { "{}" },
            latency = { "{}" },
            diagnosticFinish = { path -> finishes.incrementAndGet(); if (path.isNotEmpty()) File(path).writeBytes(ByteArray(72)); 72L },
            diagnosticSummary = { """{"sample_count":1,"actual_sample_duration_ns":5000000000,"payload_bytes":8,"framed_bytes":72,"record_count":1,"complete":true,"lossless":true}""" },
            droppedBanks = { 0L },
            droppedBytes = { 0L },
            sequenceGaps = { 0L },
            log = {},
            // Keep the worker active across the simulated Activity recreation. The injected
            // monotonic clock advances by 50 ms per read, so 1 ns ended the capture before
            // the replacement Activity could attach and made this a scheduling race test.
            durationNanos = 5_000_000_000L,
            pollIntervalMillis = 5L,
            publishArchive = { _, rawFile, rawSummary, _, _, _ -> assertEquals(72L, rawFile.length()); assertTrue(rawSummary.contains("sample_count")); publishes.incrementAndGet(); completed.countDown(); "test.zip" },
            elapsedRealtimeNanos = { testClock.getAndAdd(50_000_000L) },
            storagePreflight = false,
            environmentSnapshotProvider = { "{}" },
        ))

        // Mirrors Activity recreation: the new screen attaches while the process-owned worker keeps running.
        DiagnosticsSession.detach(firstActivity)
        DiagnosticsSession.attach(recreatedActivity)
        assertFalse(DiagnosticsSession.start(
            context = context,
            diagnosticStart = { starts.incrementAndGet(); "ok" },
            status = { "{}" },
            latency = { "{}" },
            diagnosticFinish = { path -> finishes.incrementAndGet(); if (path.isNotEmpty()) File(path).writeBytes(byteArrayOf()); 0L },
            diagnosticSummary = { "{}" },
            droppedBanks = { 0L },
            droppedBytes = { 0L },
            sequenceGaps = { 0L },
            log = {},
            durationNanos = 120_000_000L,
            pollIntervalMillis = 5L,
            publishArchive = { _, _, _, _, _, _ -> publishes.incrementAndGet(); "unexpected.zip" },
        ))

        assertTrue("the original capture should finish", completed.await(5, TimeUnit.SECONDS))
        assertEquals(1, starts.get())
        assertEquals(1, finishes.get())
        assertEquals(1, publishes.get())
        DiagnosticsSession.detach(recreatedActivity)
        firstActivity.finish()
        recreatedActivity.finish()
    }

    @Test
    fun byteBudgetWorkerStopsAndExportsExplicitInputStall() {
        val context: Context = org.robolectric.RuntimeEnvironment.getApplication()
        val activity = org.robolectric.Robolectric.buildActivity(Activity::class.java).setup().get()
        val stateCalls = AtomicInteger()
        val completed = CountDownLatch(1)
        val testClock = AtomicLong(1_000_000_000L)
        var publishedReason = ""
        var publishFailure: Throwable? = null
        val workerEvents = java.util.Collections.synchronizedList(mutableListOf<String>())
        val clockCalls = AtomicInteger()

        DiagnosticsSession.attach(activity)
        assertTrue(DiagnosticsSession.start(
            context = context,
            diagnosticStart = { "unexpected fallback" },
            diagnosticStartForMode = { mode -> assertEquals(1, mode); "ok" },
            diagnosticState = {
                // DiagnosticsSession queries native state once immediately after starting the
                // capture to align Android and native clocks. Keep the receiver active for that
                // initial query and two worker polls so telemetry is sampled before the simulated
                // input-stall termination is reported.
                when (stateCalls.incrementAndGet()) {
                    1, 2, 3 -> """{"active":true,"elapsed_ns":0,"stop_reason":"running"}"""
                    else -> """{"active":false,"elapsed_ns":125_000_000,"stop_reason":"input_stalled"}"""
                }
            },
            status = { "{}" },
            latency = { "{}" },
            diagnosticFinish = { path -> File(path).writeBytes(byteArrayOf()); 0L },
            diagnosticSummary = { """{"framed_bytes":0,"sample_count":0,"payload_bytes":0,"complete":false,"lossless":false,"stop_reason":"input_stalled"}""" },
            droppedBanks = { 0L },
            droppedBytes = { 0L },
            sequenceGaps = { 0L },
            log = { workerEvents.add(it) },
            durationNanos = null,
            mode = DiagnosticCaptureMode.TWENTY_FOUR_MIB,
            pollIntervalMillis = 5L,
            storagePreflight = false,
            publishArchive = { snapshot, rawFile, rawSummary, _, _, _ ->
                try {
                    assertEquals(0L, rawFile.length())
                    assertTrue("native input stall must retain telemetry samples", snapshot.sampleCount > 0)
                    assertTrue(rawSummary.contains("input_stalled"))
                    assertEquals(DiagnosticCaptureMode.TWENTY_FOUR_MIB, snapshot.mode)
                    publishedReason = snapshot.stopReason
                } catch (failure: Throwable) {
                    publishFailure = failure
                } finally {
                    completed.countDown()
                }
                "incomplete-test.zip"
            },
            elapsedRealtimeNanos = {
                clockCalls.incrementAndGet()
                testClock.getAndAdd(50_000_000L)
            },
            environmentSnapshotProvider = { "{}" },
        ))

        val completedInTime = completed.await(5, TimeUnit.SECONDS)
        assertTrue(
            "the byte-budget worker should terminate after native input stall; " +
                "stateCalls=" + stateCalls.get() + ", clockCalls=" + clockCalls.get() +
                ", workerEvents=" + workerEvents.toList(),
            completedInTime,
        )
        assertTrue("archive publication failed: " + publishFailure, publishFailure == null)
        assertEquals("input_stalled", publishedReason)
        assertTrue("expected initial state query and worker state polls; got " + stateCalls.get(), stateCalls.get() >= 2)
        DiagnosticsSession.detach(activity)
        activity.finish()
    }
}
