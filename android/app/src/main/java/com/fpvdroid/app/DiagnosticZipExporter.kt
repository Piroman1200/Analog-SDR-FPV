package com.fpvdroid.app

import android.content.ContentValues
import android.content.ContentUris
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
        droppedBytes: Long,
        sequenceGaps: Long,
    ): String {
        val stamp = SimpleDateFormat("yyyyMMdd-HHmmss", Locale.US)
            .format(Date(snapshot.startWallClockMs))
        val filename = "SDR-FPV-diagnostic-$stamp.zip"
        val telemetry = snapshot.telemetryJsonl +
            summaryLine(snapshot, droppedBanks, droppedBytes, sequenceGaps, dongleOutput.size)
        val telemetryBytes = telemetry.toByteArray(Charsets.UTF_8)
        val readmeBytes = readme.toByteArray(Charsets.UTF_8)
        val files = JSONObject()
            .put("telemetry.jsonl", telemetryBytes.size)
            .put("dongle-output.bin", dongleOutput.size)
            .put("README.txt", readmeBytes.size)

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
            .put("downloads_retention_limit_archives", 10)
            .put("capture_duration_target_ms", 10_000)
            .put("capture_duration_actual_ms",
                (snapshot.endElapsedRealtimeNs - snapshot.startElapsedRealtimeNs) / 1_000_000L)
            .put("capture_start_elapsed_realtime_ns", snapshot.startElapsedRealtimeNs)
            .put("capture_end_elapsed_realtime_ns", snapshot.endElapsedRealtimeNs)
            .put("capture_start_wall_clock_ms", snapshot.startWallClockMs)
            .put("capture_end_wall_clock_ms", snapshot.endWallClockMs)
            .put("telemetry_clock", "Android SystemClock.elapsedRealtimeNanos; monotonic nanoseconds")
            .put("dongle_clock", "C++ std::chrono::steady_clock; monotonic nanoseconds in its own clock domain")
            .put("telemetry_schema", "JSONL: one timestamped status/latency sample per line, plus one capture summary event")
            .put("dongle_output_format", "SDFP v1 framed packed Bank.data records; little-endian 64-byte header followed by payload")
            .put("dongle_output_header", JSONObject()
                .put("magic_ascii", "SDFP")
                .put("version", 1)
                .put("header_bytes", 64)
                .put("fields", "magic:u32,version:u16,header_bytes:u16,payload_bytes:u32,generation:u32,sequence:u64,sampled_steady_ns:i64,sample_rate_hz:f64,hardware_centre_hz:f64,carrier_shift_hz:f64,gain_db:f32,flags:u32")
                .put("flags", JSONObject().put("bit_0", "generation or sequence discontinuity from previous saved bank")))
            .put("telemetry_sample_count", snapshot.sampleCount)
            .put("telemetry_dropped_samples", snapshot.droppedSamples)
            .put("dongle_bank_drop_count", droppedBanks)
            .put("dongle_bank_dropped_bytes", droppedBytes)
            .put("dongle_raw_output_limit_bytes", 8 * 1024 * 1024)
            .put("dongle_producer_queue_slots", 16)
            .put("dongle_producer_slot_bytes", 512 * 1024)
            .put("dongle_sequence_gap_count", sequenceGaps)
            .put("dongle_output_bytes", dongleOutput.size)
            .put("dongle_output_truncated", droppedBanks > 0 || droppedBytes > 0 || sequenceGaps > 0)
            .put("files", files)
            .put("limitations", "Binary contains packed Bank.data at the radio stream boundary, not raw USB transfer framing. The preallocated producer queue has 16 slots of 512 KiB; the writer output is capped at 8 MiB. Whole-bank queue/budget drops, exact omitted byte counts and sequence discontinuities are counted. USB, DSP, decoder, fusion and render counters are included where exposed by status telemetry. Optical loopback measurements remain separate from internal pipeline timing.")

        // Include the manifest's own final byte size. Iterate because adding the size field can change digit count.
        var manifestBytes = manifest.toString(2).toByteArray(Charsets.UTF_8)
        repeat(8) {
            val previous = files.optInt("manifest.json", -1)
            if (previous == manifestBytes.size) return@repeat
            files.put("manifest.json", manifestBytes.size)
            manifestBytes = manifest.toString(2).toByteArray(Charsets.UTF_8)
        }

        if (files.optInt("manifest.json", -1) != manifestBytes.size)
            throw IOException("Manifest file-size metadata did not stabilize")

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
                    put(zip, "manifest.json", manifestBytes)
                    put(zip, "telemetry.jsonl", telemetryBytes)
                    put(zip, "dongle-output.bin", dongleOutput)
                    put(zip, "README.txt", readmeBytes)
                    zip.finish()
                }
            } ?: throw IOException("Downloads provider returned no output stream")

            // Re-open the pending item and read every entry to EOF; ZipInputStream validates each entry CRC.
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
            // Retain the ten newest archives created by this feature; pruning runs only after
            // the new archive is fully verified and visible in Downloads.
            runCatching { pruneOldCaptures(context, keep = 10) }
            return "Downloads/$filename"
        } catch (e: Exception) {
            runCatching { resolver.delete(uri, null, null) }
            throw e
        }
    }

    private fun pruneOldCaptures(context: Context, keep: Int) {
        val resolver = context.contentResolver
        val ids = mutableListOf<Long>()
        resolver.query(
            MediaStore.Downloads.EXTERNAL_CONTENT_URI,
            arrayOf("_id"),
            "${MediaStore.MediaColumns.DISPLAY_NAME} LIKE ?",
            arrayOf("SDR-FPV-diagnostic-%"),
            "${MediaStore.MediaColumns.DATE_ADDED} DESC, _id DESC",
        )?.use { cursor ->
            while (cursor.moveToNext()) ids += cursor.getLong(0)
        } ?: return
        ids.drop(keep).forEach { id ->
            resolver.delete(ContentUris.withAppendedId(MediaStore.Downloads.EXTERNAL_CONTENT_URI, id), null, null)
        }
    }

    private fun summaryLine(
        snapshot: DiagnosticsCapture.Snapshot,
        droppedBanks: Long,
        droppedBytes: Long,
        sequenceGaps: Long,
        binaryBytes: Int,
    ): String = JSONObject()
        .put("event", "diagnostic_capture_summary")
        .put("elapsed_realtime_start_ns", snapshot.startElapsedRealtimeNs)
        .put("elapsed_realtime_end_ns", snapshot.endElapsedRealtimeNs)
        .put("telemetry_sample_count", snapshot.sampleCount)
        .put("telemetry_dropped_samples", snapshot.droppedSamples)
        .put("dongle_bank_drop_count", droppedBanks)
        .put("dongle_bank_dropped_bytes", droppedBytes)
        .put("dongle_sequence_gap_count", sequenceGaps)
        .put("dongle_output_bytes", binaryBytes)
        .put("dongle_output_truncated", droppedBanks > 0 || droppedBytes > 0 || sequenceGaps > 0)
        .toString() + "\n"

    private val readme = """
        fpvDROID ten-second diagnostic capture

        Contents
        - manifest.json: schema, device/build metadata, capture interval, file sizes and drop counts.
        - telemetry.jsonl: one JSON object per status/latency sample, timestamped with Android elapsedRealtimeNanos,
          followed by a diagnostic_capture_summary event.
        - dongle-output.bin: consecutive SDFP v1 records. Each record starts with a 64-byte little-endian
          header: magic "SDFP", version, header length, payload length, stream generation, bank sequence,
          sampled std::chrono::steady_clock timestamp, sample rate, hardware centre, carrier shift, gain and
          flags (bit 0 marks a generation/sequence discontinuity). The header is followed by exact packed
          Bank.data bytes.
        - README.txt: this document.

        The app retains the ten newest diagnostic ZIPs in Downloads and prunes older app-generated captures only after a new archive has been verified and published. Move/share an older archive elsewhere if it must be retained.

        Capture starts at the user's button press; no pre-trigger rolling history is included. The native
        capture compares each bank's sampled timestamp with the trigger timestamp to exclude in-flight
        pre-trigger data. Telemetry continues for ten seconds. The native producer uses 16 preallocated
        512 KiB SPSC slots; a dedicated writer drains them into an 8 MiB bounded output. Whole banks that
        do not fit are omitted and counted in manifest.json and the final JSONL summary. Sequence and
        generation fields allow consumers to detect discontinuities.

        This is packed dongle output at the radio stream boundary, not raw USB transfer packets and not the
        legacy unpacked .cs16 IQ format. USB/DSP/fusion/render counters are included where available in
        status telemetry. Android elapsedRealtimeNanos and native steady_clock are distinct clock domains.
        Internal capture-to-display timing is not end-to-end optical latency.
    """.trimIndent() + "\n"

    private fun put(zip: ZipOutputStream, name: String, bytes: ByteArray) {
        zip.putNextEntry(ZipEntry(name))
        zip.write(bytes)
        zip.closeEntry()
    }
}
