package com.fpvdroid.app

import android.content.ContentValues
import android.content.Context
import android.os.Build
import android.os.Environment
import android.provider.MediaStore
import org.json.JSONObject
import java.io.BufferedInputStream
import java.io.BufferedOutputStream
import java.io.IOException
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.zip.ZipEntry
import java.util.zip.ZipInputStream
import java.util.zip.ZipOutputStream

/** Writes and verifies one atomic, user-visible diagnostic archive in the public Downloads collection. */
internal object DiagnosticZipExporter {
    fun export(
        context: Context,
        snapshot: DiagnosticsCapture.Snapshot,
        dongleOutput: ByteArray,
        droppedBanks: Long,
        sequenceGaps: Long,
    ): String {
        val stamp = SimpleDateFormat("yyyyMMdd-HHmmss", Locale.US).format(Date())
        val filename = "SDR-FPV-diagnostic-$stamp.zip"
        val manifest = JSONObject()
            .put("schema", "fpvdroid.diagnostic.v1")
            .put("app_id", context.packageName)
            .put("app_version", runCatching {
                @Suppress("DEPRECATION")
                context.packageManager.getPackageInfo(context.packageName, 0).versionName ?: "unknown"
            }.getOrDefault("unknown"))
            .put("device_manufacturer", Build.MANUFACTURER)
            .put("device_model", Build.MODEL)
            .put("android_release", Build.VERSION.RELEASE)
            .put("android_sdk", Build.VERSION.SDK_INT)
            .put("capture_trigger", "user_button_press")
            .put("capture_duration_target_ms", 10_000)
            .put("capture_start_elapsed_realtime_ns", snapshot.startElapsedRealtimeNs)
            .put("capture_end_elapsed_realtime_ns", snapshot.endElapsedRealtimeNs)
            .put("capture_start_wall_clock_ms", snapshot.startWallClockMs)
            .put("capture_end_wall_clock_ms", snapshot.endWallClockMs)
            .put("clock", "Android SystemClock.elapsedRealtimeNanos; monotonic nanoseconds")
            .put("dongle_clock", "C++ std::chrono::steady_clock; monotonic nanoseconds in its own clock domain")
            .put("telemetry_schema", "JSONL: one timestamped status/latency sample per line")
            .put("dongle_output_format", "SDFP v1 framed packed Bank.data records; little-endian 64-byte header followed by payload")
            .put("dongle_output_header", JSONObject()
                .put("magic_ascii", "SDFP")
                .put("version", 1)
                .put("header_bytes", 64)
                .put("fields", "magic:u32,version:u16,header_bytes:u16,payload_bytes:u32,generation:u32,sequence:u64,sampled_elapsed_ns:i64,sample_rate_hz:f64,hardware_centre_hz:f64,carrier_shift_hz:f64,gain_db:f32,flags:u32"))
            .put("telemetry_sample_count", snapshot.sampleCount)
            .put("telemetry_dropped_samples", snapshot.droppedSamples)
            .put("dongle_bank_drop_count", droppedBanks)
            .put("dongle_sequence_gap_count", sequenceGaps)
            .put("dongle_output_bytes", dongleOutput.size)
            .put("dongle_output_truncated", droppedBanks > 0 || sequenceGaps > 0)
            .put("dongle_output_sequence_gaps", sequenceGaps)
            .put("files", JSONObject()
                .put("telemetry.jsonl", (snapshot.telemetryJsonl + summaryLine(snapshot, droppedBanks, sequenceGaps, dongleOutput.size)).toByteArray(Charsets.UTF_8).size)
                .put("dongle-output.bin", dongleOutput.size))
            .put("limitations", "The binary contains packed Bank.data at the radio stream boundary, not USB transfer framing. USB errors/restarts and DSP/fusion/render counters are represented where exposed by status telemetry. The raw-bank payload is capped at 8 MiB; omitted whole banks and sequence gaps are counted.")
            .toString(2)
        val telemetry = snapshot.telemetryJsonl + summaryLine(snapshot, droppedBanks, sequenceGaps, dongleOutput.size)
        val readme = """
            fpvDROID ten-second diagnostic capture

            Contents
            - manifest.json: schema, device/build metadata, capture interval and drop counts.
            - telemetry.jsonl: one JSON object per sample, timestamped with Android elapsedRealtimeNanos.
              Each row contains status and latency objects from the same polling instant.
            - dongle-output.bin: consecutive SDFP v1 records. Each record starts with a 64-byte
              little-endian header: magic "SDFP", version, header length, payload length, stream
              generation, bank sequence, sampled std::chrono::steady_clock timestamp, sample rate, hardware centre,
              carrier shift, gain and flags (bit 0 marks a generation/sequence discontinuity). The header is followed by the exact packed Bank.data bytes.
            - README.txt: this document.

            Capture starts at the user's button press; no pre-trigger rolling history is included.
            Telemetry continues for ten seconds. Raw bank data is bounded to 8 MiB; whole banks that
            do not fit are omitted and counted in manifest.json. Sequence and generation fields allow
            consumers to detect gaps. This is packed dongle output, not raw USB transfer packets and
            not the legacy unpacked .cs16 IQ format.

            Clock: Android elapsedRealtimeNanos (monotonic). Raw bank timestamps use C++ std::chrono::steady_clock, a separate monotonic clock domain. Stage latency fields retain the clock
            semantics documented by the native status/latency producers; do not interpret a
            capture-to-display proxy as end-to-end optical latency.
        """.trimIndent() + "\n"

        val values = ContentValues().apply {
            put(MediaStore.MediaColumns.DISPLAY_NAME, filename)
            put(MediaStore.MediaColumns.MIME_TYPE, "application/zip")
            put(MediaStore.MediaColumns.RELATIVE_PATH, Environment.DIRECTORY_DOWNLOADS)
            put(MediaStore.MediaColumns.IS_PENDING, 1)
        }
        val resolver = context.contentResolver
        val uri = resolver.insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, values)
            ?: throw IOException("Downloads provider refused to create the archive")
        try {
            resolver.openOutputStream(uri, "w")?.use { raw ->
                ZipOutputStream(BufferedOutputStream(raw)).use { zip ->
                    put(zip, "manifest.json", manifest.toByteArray(Charsets.UTF_8))
                    put(zip, "telemetry.jsonl", telemetry.toByteArray(Charsets.UTF_8))
                    put(zip, "dongle-output.bin", dongleOutput)
                    put(zip, "README.txt", readme.toByteArray(Charsets.UTF_8))
                    zip.finish()
                }
            } ?: throw IOException("Downloads provider returned no output stream")

            // Re-open the pending MediaStore item and read every entry to EOF. ZipInputStream checks CRCs.
            val expected = setOf("manifest.json", "telemetry.jsonl", "dongle-output.bin", "README.txt")
            val found = linkedSetOf<String>()
            resolver.openInputStream(uri)?.use { input ->
                ZipInputStream(BufferedInputStream(input)).use { zip ->
                    val scratch = ByteArray(32 * 1024)
                    while (true) {
                        val entry = zip.nextEntry ?: break
                        if (!expected.contains(entry.name) || !found.add(entry.name))
                            throw IOException("Unexpected or duplicate ZIP entry: ${entry.name}")
                        while (zip.read(scratch) >= 0) { /* consume to validate CRC */ }
                        zip.closeEntry()
                    }
                }
            } ?: throw IOException("Cannot verify the completed archive")
            if (found != expected) throw IOException("Diagnostic archive is incomplete: $found")

            val published = ContentValues().apply { put(MediaStore.MediaColumns.IS_PENDING, 0) }
            if (resolver.update(uri, published, null, null) != 1)
                throw IOException("Downloads provider did not publish the verified archive")
            return "Downloads/$filename"
        } catch (e: Exception) {
            runCatching { resolver.delete(uri, null, null) }
            throw e
        }
    }

    private fun summaryLine(
        snapshot: DiagnosticsCapture.Snapshot,
        droppedBanks: Long,
        sequenceGaps: Long,
        binaryBytes: Int,
    ): String = JSONObject()
        .put("event", "diagnostic_capture_summary")
        .put("elapsed_realtime_start_ns", snapshot.startElapsedRealtimeNs)
        .put("elapsed_realtime_end_ns", snapshot.endElapsedRealtimeNs)
        .put("telemetry_sample_count", snapshot.sampleCount)
        .put("telemetry_dropped_samples", snapshot.droppedSamples)
        .put("dongle_bank_drop_count", droppedBanks)
        .put("dongle_sequence_gap_count", sequenceGaps)
        .put("dongle_output_bytes", binaryBytes)
        .put("dongle_output_truncated", droppedBanks > 0 || sequenceGaps > 0)
        .toString() + "\n"

    private fun put(zip: ZipOutputStream, name: String, bytes: ByteArray) {
        zip.putNextEntry(ZipEntry(name))
        zip.write(bytes)
        zip.closeEntry()
    }
}
