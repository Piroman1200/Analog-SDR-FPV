package com.fpvdroid.app

import android.content.ContentValues
import android.content.Context
import android.os.Environment
import android.provider.MediaStore
import org.json.JSONObject
import java.io.IOException
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/** Publishes a verified optical-latency result through the same ZIP codec and Downloads transaction as diagnostics. */
internal object LatencyZipExporter {
    fun exportText(context: Context, startedAtWallClockMs: Long, resultText: String): String {
        val stamp = SimpleDateFormat("yyyy-MM-dd_HH-mm-ss", Locale.US).format(Date(startedAtWallClockMs))
        val filename = "latency-test_${stamp}_optical-loopback.txt"
        val values = ContentValues().apply {
            put(MediaStore.MediaColumns.DISPLAY_NAME, filename)
            put(MediaStore.MediaColumns.MIME_TYPE, "text/plain")
            put(MediaStore.MediaColumns.RELATIVE_PATH, Environment.DIRECTORY_DOWNLOADS)
            put(MediaStore.MediaColumns.IS_PENDING, 1)
        }
        val resolver = context.contentResolver
        val uri = resolver.insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, values)
            ?: throw IOException("Downloads provider refused to create the latency results file")
        try {
            resolver.openOutputStream(uri, "w")?.use { it.write(resultText.toByteArray(Charsets.UTF_8)) }
                ?: throw IOException("Downloads provider returned no output stream")
            val published = ContentValues().apply { put(MediaStore.MediaColumns.IS_PENDING, 0) }
            if (resolver.update(uri, published, null, null) != 1) throw IOException("Could not publish latency results file")
        } catch (e: Exception) {
            resolver.delete(uri, null, null)
            throw e
        }
        return "Downloads/$filename"
    }

    fun export(
        context: Context,
        startedAtWallClockMs: Long,
        mode: String,
        resultJson: String,
        telemetryJsonl: String?,
    ): String {
        val safeMode = mode.lowercase(Locale.US).replace(Regex("[^a-z0-9_-]+"), "-").trim('-')
            .ifEmpty { "optical" }
        val stamp = SimpleDateFormat("yyyy-MM-dd_HH-mm-ss", Locale.US).format(Date(startedAtWallClockMs))
        val filename = "latency-test_${stamp}_${safeMode}.zip"
        val resultBytes = JSONObject(resultJson).toString(2).toByteArray(Charsets.UTF_8)
        val readmeBytes = (
            "fpvDROID optical latency test\n\n" +
            "result.json contains the optical-loopback result and its measurement-quality metadata.\n" +
            if (telemetryJsonl == null) "Telemetry capture was disabled; telemetry.jsonl is intentionally omitted.\n"
            else "telemetry.jsonl contains bounded decoder/presentation telemetry collected during the run.\n"
        ).toByteArray(Charsets.UTF_8)
        val entries = linkedMapOf<String, ByteArray>(
            "result.json" to resultBytes,
            "README.txt" to readmeBytes,
        )
        telemetryJsonl?.let { entries["telemetry.jsonl"] = it.toByteArray(Charsets.UTF_8) }
        val fileSizes = JSONObject()
        entries.forEach { (name, bytes) -> fileSizes.put(name, bytes.size) }
        val manifest = JSONObject()
            .put("schema", "fpvdroid.optical-latency.v1")
            .put("capture_mode", safeMode)
            .put("capture_start_wall_clock_ms", startedAtWallClockMs)
            .put("telemetry_included", telemetryJsonl != null)
            .put("files", fileSizes)
        var manifestBytes = manifest.toString(2).toByteArray(Charsets.UTF_8)
        repeat(8) {
            if (fileSizes.optInt("manifest.json", -1) == manifestBytes.size) return@repeat
            fileSizes.put("manifest.json", manifestBytes.size)
            manifestBytes = manifest.toString(2).toByteArray(Charsets.UTF_8)
        }
        if (fileSizes.optInt("manifest.json", -1) != manifestBytes.size)
            throw IOException("Latency manifest file-size metadata did not stabilize")
        val archiveEntries = linkedMapOf("manifest.json" to manifestBytes).apply { putAll(entries) }

        val values = ContentValues().apply {
            put(MediaStore.MediaColumns.DISPLAY_NAME, filename)
            put(MediaStore.MediaColumns.MIME_TYPE, "application/zip")
            put(MediaStore.MediaColumns.RELATIVE_PATH, Environment.DIRECTORY_DOWNLOADS)
            put(MediaStore.MediaColumns.IS_PENDING, 1)
        }
        val resolver = context.contentResolver
        val uri = resolver.insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, values)
            ?: throw IOException("Downloads provider refused to create the latency archive")
        val published = ContentValues().apply { put(MediaStore.MediaColumns.IS_PENDING, 0) }
        DiagnosticArchiveTransaction.publish(
            writeAndVerify = {
                resolver.openOutputStream(uri, "w")?.use { output ->
                    DiagnosticZipArchive.writeEntries(output, archiveEntries)
                } ?: throw IOException("Downloads provider returned no output stream")
                resolver.openInputStream(uri)?.use { input ->
                    DiagnosticZipArchive.verify(input, archiveEntries.keys)
                } ?: throw IOException("Cannot verify the completed latency archive")
                filename
            },
            publish = { resolver.update(uri, published, null, null) == 1 },
            deletePending = { resolver.delete(uri, null, null) },
        )
        return "Downloads/$filename"
    }
}
