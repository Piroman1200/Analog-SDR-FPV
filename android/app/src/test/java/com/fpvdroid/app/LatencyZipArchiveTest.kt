package com.fpvdroid.app

import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class LatencyZipArchiveTest {
    @Test
    fun verifiesLatencyArchiveWithoutTelemetry() {
        val entries = archiveEntries(includeTelemetry = false)
        val output = ByteArrayOutputStream()
        DiagnosticZipArchive.writeEntries(output, entries)
        DiagnosticZipArchive.verify(ByteArrayInputStream(output.toByteArray()), entries.keys)
        assertEquals(setOf("manifest.json", "result.json", "README.txt"), entries.keys)
    }

    @Test
    fun verifiesLatencyArchiveWithOptionalTelemetry() {
        val entries = archiveEntries(includeTelemetry = true)
        val output = ByteArrayOutputStream()
        DiagnosticZipArchive.writeEntries(output, entries)
        DiagnosticZipArchive.verify(ByteArrayInputStream(output.toByteArray()), entries.keys)
        assertEquals(setOf("manifest.json", "result.json", "telemetry.jsonl", "README.txt"), entries.keys)
    }

    private fun archiveEntries(includeTelemetry: Boolean): Map<String, ByteArray> {
        val payloads = linkedMapOf(
            "result.json" to """{"accepted":true}""".toByteArray(),
            "README.txt" to "optical latency test".toByteArray(),
        )
        if (includeTelemetry) payloads["telemetry.jsonl"] = """{"rows":[]}\n""".toByteArray()
        val files = JSONObject()
        payloads.forEach { (name, bytes) -> files.put(name, bytes.size) }
        val manifest = JSONObject()
            .put("schema", "fpvdroid.optical-latency.v1")
            .put("telemetry_included", includeTelemetry)
            .put("files", files)
        var manifestBytes = manifest.toString().toByteArray()
        repeat(8) {
            if (files.optInt("manifest.json", -1) != manifestBytes.size) {
                files.put("manifest.json", manifestBytes.size)
                manifestBytes = manifest.toString().toByteArray()
            }
        }
        return linkedMapOf("manifest.json" to manifestBytes).apply { putAll(payloads) }
    }
}
