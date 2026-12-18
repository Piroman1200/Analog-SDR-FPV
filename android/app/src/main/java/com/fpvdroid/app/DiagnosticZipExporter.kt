package com.fpvdroid.app

import android.content.ContentValues
import android.content.ContentUris
import android.content.Context
import android.os.Build
import android.os.Environment
import android.provider.MediaStore
import org.json.JSONObject
import java.io.IOException
import java.io.File
import java.security.MessageDigest
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/** Writes and verifies one atomic, user-visible diagnostic archive in the public Downloads collection. */
internal object DiagnosticZipExporter {
    fun export(
        context: Context,
        snapshot: DiagnosticsCapture.Snapshot,
        dongleOutput: File,
        rawSummaryJson: String,
        droppedBanks: Long,
        droppedBytes: Long,
        sequenceGaps: Long,
        internalTelemetryPath: String? = null,
    ): String {
        val rawSummary = JSONObject(rawSummaryJson)
        val rawSha256 = try {
            sha256(dongleOutput)
        } catch (failure: Exception) {
            throw IOException("Raw capture SHA-256 failed: ${failure.message}", failure)
        }
        val stamp = SimpleDateFormat("yyyyMMdd-HHmmss", Locale.US)
            .format(Date(snapshot.startWallClockMs))
        val modeTag = if (snapshot.mode == DiagnosticCaptureMode.FIVE_SECONDS) "5s" else "24MiB"
        val filename = "SDR-FPV-diagnostic-$modeTag-$stamp.zip"
        val telemetry = snapshot.telemetryJsonl +
            summaryLine(snapshot, droppedBanks, droppedBytes, sequenceGaps, dongleOutput.length(), rawSummary)
        val telemetryBytes = telemetry.toByteArray(Charsets.UTF_8)
        if (telemetryBytes.size > DiagnosticsCapture.MAX_TELEMETRY_BYTES) {
            throw IOException(
                "Telemetry JSONL exceeds the ${DiagnosticsCapture.MAX_TELEMETRY_BYTES}-byte capture limit " +
                    "(${telemetryBytes.size} bytes including the final summary)"
            )
        }
        val readmeBytes = readme.toByteArray(Charsets.UTF_8)
        val fiveSecondMode = snapshot.mode == DiagnosticCaptureMode.FIVE_SECONDS
        val rawCapacityBytes = if (fiveSecondMode)
            40_000_000L * 8L * 5L + 24_415L * 64L + 32L * 1024L * 1024L
        else 24L * 1024L * 1024L + 385L * 64L
        val requiredStorageBytes = rawCapacityBytes * 2L + 128L * 1024L * 1024L
        val files = JSONObject()
            .put("telemetry.jsonl", telemetryBytes.size)
            .put("dongle-output.bin", dongleOutput.length())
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
            .put("build_fingerprint", Build.FINGERPRINT)
            .put("board", Build.BOARD)
            .put("hardware", Build.HARDWARE)
            .put("bootloader", Build.BOOTLOADER)
            .put("supported_abis", org.json.JSONArray(Build.SUPPORTED_ABIS.toList()))
            .put("build_type", if ((context.applicationInfo.flags and android.content.pm.ApplicationInfo.FLAG_DEBUGGABLE) != 0) "debug" else "release")
            .put("git_commit_sha", JSONObject.NULL)
            .put("capture_trigger", "user_button_press")
            .put("capture_mode", snapshot.mode.name.lowercase())
            .put("capture_stop_reason", snapshot.stopReason)
            .put("capture_complete", rawSummary.optBoolean("complete", false))
            .put("capture_target_payload_bytes", if (fiveSecondMode) 1_600_000_000L else 24L * 1024L * 1024L)
            .put("telemetry_buffering", "in-memory for the selected capture interval; persisted to app-private internal storage after capture")
            .put("internal_telemetry_path", internalTelemetryPath ?: JSONObject.NULL)
            .put("downloads_retention_limit_archives", 10)
            .put("capture_duration_target_ms", if (fiveSecondMode) 5_000 else JSONObject.NULL)
            .put("capture_duration_actual_ms",
                (snapshot.endElapsedRealtimeNs - snapshot.startElapsedRealtimeNs) / 1_000_000L)
            .put("capture_start_elapsed_realtime_ns", snapshot.startElapsedRealtimeNs)
            .put("capture_end_elapsed_realtime_ns", snapshot.endElapsedRealtimeNs)
            .put("capture_start_wall_clock_ms", snapshot.startWallClockMs)
            .put("capture_end_wall_clock_ms", snapshot.endWallClockMs)
            .put("telemetry_clock", "Android SystemClock.elapsedRealtimeNanos; monotonic nanoseconds")
            .put("dongle_clock", "C++ std::chrono::steady_clock; monotonic nanoseconds in its own clock domain")
            .put("telemetry_raw_clock_alignment", "Android elapsed-realtime start is mapped from native steady-clock elapsed time immediately after capture start; end is mapped using the native elapsed duration so both records describe the same capture interval")
            .put("telemetry_schema", "JSONL: one timestamped status/latency sample per line, plus one capture summary event")
            .put("dongle_output_format", "SDFP v2 framed packed Bank.data records; little-endian 64-byte header followed by payload")
            .put("dongle_output_header", JSONObject()
                .put("magic_ascii", "SDFP")
                .put("version", 2)
                .put("header_bytes", 64)
                .put("fields", "magic:u32,version:u16,header_bytes:u16,payload_bytes:u32,generation:u32,sequence:u64,first_sample_steady_ns:i64,sample_rate_hz:f64,hardware_centre_hz:f64,carrier_shift_hz:f64,gain_db:f32,flags:u32")
                .put("flags", JSONObject().put("bit_0", "generation or sequence discontinuity from previous saved bank")
                .put("bit_1", "sample-time discontinuity beyond the 1 us timestamp tolerance")
                .put("bit_2", "final record ends exactly at the 24 MiB raw-payload budget")))
            .put("telemetry_sample_count", snapshot.sampleCount)
            .put("telemetry_dropped_samples", snapshot.droppedSamples)
            .put("telemetry_capture_limit_bytes", DiagnosticsCapture.MAX_TELEMETRY_BYTES)
            .put("telemetry_truncated", snapshot.droppedSamples > 0)
            .put("dongle_bank_drop_count", droppedBanks)
            .put("dongle_bank_dropped_bytes", droppedBytes)
            .put("dongle_raw_staging", "selected-mode preallocated native RAM; no disk writes during capture; background dump after capture")
            .put("dongle_raw_capacity_bytes", rawCapacityBytes)
            .put("dongle_memory_safety_margin_bytes", 256L * 1024L * 1024L)
            .put("required_storage_bytes_raw_plus_zip", requiredStorageBytes)
            .put("dongle_raw_complete", rawSummary.optBoolean("complete", false))
            .put("dongle_raw_stop_reason", rawSummary.optString("stop_reason", "unknown"))
            .put("dongle_raw_effective_payload_bytes_per_second", rawSummary.optDouble("effective_payload_bytes_per_second", 0.0))
            .put("dongle_raw_sha256", rawSha256)
            .put("dongle_raw_capture_summary", rawSummary)
            .put("dongle_raw_sample_count", rawSummary.optLong("sample_count"))
            .put("dongle_raw_actual_sample_duration_ns", rawSummary.optLong("actual_sample_duration_ns"))
            .put("dongle_raw_sample_time_gaps", rawSummary.optLong("sample_time_gaps"))
            .put("dongle_raw_payload_bytes", rawSummary.optLong("payload_bytes"))
            .put("dongle_raw_framed_bytes", rawSummary.optLong("framed_bytes"))
            .put("dongle_raw_record_count", rawSummary.optLong("record_count"))
            .put("dongle_raw_payload_integrity_valid", rawSummary.optBoolean("payload_integrity_valid", false))
            .put("dongle_raw_framing_integrity_valid", rawSummary.optBoolean("framing_integrity_valid", false))
            .put("dongle_raw_first_sample_steady_ns", rawSummary.optLong("first_sample_steady_ns"))
            .put("dongle_raw_last_sample_steady_ns", rawSummary.optLong("last_sample_steady_ns"))
            .put("dongle_raw_lossless", rawSummary.optBoolean("lossless", false) &&
                droppedBanks == 0L && droppedBytes == 0L && sequenceGaps == 0L)
            .put("diagnostic_stage_timing", "watch DSP/demod bank handling, decoder A/B, fusion process and frame-output assembly/sink; count, average, worst, approximate histogram P95 and last CPU core; collected only while recording")
            .put("diagnostic_environment_sampling_interval_ms", 1000)
            .put("diagnostic_environment_fields", "per-core current frequency where readable; Android thermal severity; raw thermal-zone values with driver-defined units; unavailable fields are null")
            .put("unavailable_diagnostic_metrics", org.json.JSONArray(listOf("per-core frequency history beyond 1-second samples", "GPU clock and temperature", "raw output-frame samples", "per-field event timeline beyond timestamped status snapshots", "native source-build Git SHA")))
            .put("dongle_sequence_gap_count", sequenceGaps)
            .put("dongle_output_bytes", dongleOutput.length())
            .put("dongle_output_truncated", !rawSummary.optBoolean("lossless", false) ||
                droppedBanks > 0 || droppedBytes > 0 || sequenceGaps > 0)
            .put("files", files)
            .put("limitations", "Binary contains packed Bank.data at the radio stream boundary, not raw USB transfer framing. The RTL8812BU exposes two spatial RX paths packed into one 64-bit sample word; they are not independent tuners. Raw data is staged in preallocated RAM for the full five-second interval, then dumped by the diagnostics worker. Any rejected bank, sequence gap or short capture is reported and the recording must not be described as lossless.")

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
        val published = ContentValues().apply { put(MediaStore.MediaColumns.IS_PENDING, 0) }
        var exportPhase = "ZIP writing"
        val result = try {
            DiagnosticArchiveTransaction.publish(
                writeAndVerify = {
                    exportPhase = "ZIP writing"
                    resolver.openOutputStream(uri, "w")?.use { raw ->
                        DiagnosticZipArchive.write(raw, manifestBytes, telemetryBytes, dongleOutput, readmeBytes)
                    } ?: throw IOException("Downloads provider returned no output stream")

                    exportPhase = "ZIP read-back verification"
                    resolver.openInputStream(uri)?.use { input ->
                        DiagnosticZipArchive.verify(input)
                    } ?: throw IOException("Cannot verify the completed archive")
                    filename
                },
                publish = {
                    exportPhase = "Downloads publication"
                    resolver.update(uri, published, null, null) == 1
                },
                deletePending = { resolver.delete(uri, null, null) },
            )
        } catch (failure: Exception) {
            throw IOException("Diagnostic archive failed during $exportPhase: ${failure.message}", failure)
        }
        // Retain the ten newest archives; pruning runs only after the new archive is verified and visible.
        runCatching { pruneOldCaptures(context, keep = 10) }
        return "Downloads/$result"
    }

    private fun sha256(file: File): String {
        val digest = MessageDigest.getInstance("SHA-256")
        file.inputStream().buffered(1024 * 1024).use { input ->
            val buffer = ByteArray(1024 * 1024)
            while (true) {
                val count = input.read(buffer)
                if (count < 0) break
                if (count > 0) digest.update(buffer, 0, count)
            }
        }
        return digest.digest().joinToString("") { "%02x".format(it) }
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
        DiagnosticArchiveTransaction.idsToDelete(ids, keep).forEach { id ->
            resolver.delete(ContentUris.withAppendedId(MediaStore.Downloads.EXTERNAL_CONTENT_URI, id), null, null)
        }
    }

    private fun summaryLine(
        snapshot: DiagnosticsCapture.Snapshot,
        droppedBanks: Long,
        droppedBytes: Long,
        sequenceGaps: Long,
        binaryBytes: Long,
        rawSummary: JSONObject,
    ): String = JSONObject()
        .put("event", "diagnostic_capture_summary")
        .put("capture_mode", snapshot.mode.name.lowercase())
        .put("capture_stop_reason", snapshot.stopReason)
        .put("capture_duration_actual_ns", snapshot.endElapsedRealtimeNs - snapshot.startElapsedRealtimeNs)
        .put("dongle_target_payload_bytes", rawSummary.optLong("target_payload_bytes"))
        .put("dongle_effective_payload_bytes_per_second", rawSummary.optDouble("effective_payload_bytes_per_second"))
        .put("dongle_capture_complete", rawSummary.optBoolean("complete", false))
        .put("elapsed_realtime_start_ns", snapshot.startElapsedRealtimeNs)
        .put("elapsed_realtime_end_ns", snapshot.endElapsedRealtimeNs)
        .put("telemetry_sample_count", snapshot.sampleCount)
        .put("telemetry_dropped_samples", snapshot.droppedSamples)
        .put("telemetry_capture_limit_bytes", DiagnosticsCapture.MAX_TELEMETRY_BYTES)
        .put("telemetry_truncated", snapshot.droppedSamples > 0)
        .put("dongle_bank_drop_count", droppedBanks)
        .put("dongle_bank_dropped_bytes", droppedBytes)
        .put("dongle_sequence_gap_count", sequenceGaps)
        .put("dongle_output_bytes", binaryBytes)
        .put("dongle_raw_sample_count", rawSummary.optLong("sample_count"))
        .put("dongle_raw_actual_sample_duration_ns", rawSummary.optLong("actual_sample_duration_ns"))
        .put("dongle_raw_record_count", rawSummary.optLong("record_count"))
        .put("dongle_raw_sample_time_gaps", rawSummary.optLong("sample_time_gaps"))
        .put("dongle_output_truncated", !rawSummary.optBoolean("lossless", false) ||
            droppedBanks > 0 || droppedBytes > 0 || sequenceGaps > 0)
        .toString() + "\n"

    private val readme = """
        fpvDROID diagnostic capture (5-second or 24 MiB mode)

        Contents
        - manifest.json: schema, device/build metadata, exact raw sample count and sample-time coverage, payload/framed byte counts, SHA-256, integrity checks and drop counts.
        - telemetry.jsonl: timestamped status/latency snapshots at 100 ms cadence, with per-stage and per-line timing,
          queue/drop counters, render metrics and once-per-second CPU-frequency/thermal observations, followed
          by a diagnostic_capture_summary event.
        - dongle-output.bin: consecutive SDFP v2 records. Each record starts with a 64-byte little-endian
          header: magic "SDFP", version 2, header length, payload length, stream generation, bank sequence,
          first-retained-sample std::chrono::steady_clock timestamp, sample rate, hardware centre, carrier shift, gain and
          flags (bit 0 marks a generation/sequence discontinuity; bit 1 marks a sample-time discontinuity; bit 2 marks
          the final record at the exact 24 MiB payload boundary). The header is followed by exact packed
          Bank.data bytes.
        - README.txt: this document.

        The app retains the ten newest diagnostic ZIPs in Downloads and prunes older app-generated captures only after a new archive has been verified and published. Move/share an older archive elsewhere if it must be retained.
        The complete telemetry JSONL is buffered in RAM for the selected capture interval, then atomically saved and read-back verified in app-private internal storage under files/diagnostics/. The ten newest internal telemetry snapshots are retained.

        Capture starts at the user's button press; no pre-trigger rolling history is included. In 5-second mode,
        sample-aligned bank payloads are clipped to the five-second monotonic-time window and may reach 1.6 GB
        at 40 MS/s. Native code preflights the full raw staging capacity plus a 256 MiB safety margin.
        In 24 MiB mode, capture continues for a dynamic duration until exactly 24 MiB of raw payload has been
        accepted. It reserves only 24 MiB plus bounded 64-byte record headers and the same safety margin;
        it never allocates the five-second staging buffer. The final record carries flag bit 2 to identify the
        exact payload-budget boundary. A one-second input stall terminates this mode as incomplete with
        stop_reason=input_stalled. Both modes perform no disk writes during acquisition and dump from the
        preallocated native buffer on the diagnostics worker.
        
        The complete selected-mode raw capture remains in preallocated RAM throughout the interval. No raw
        file writes, compression, checksumming or writer-thread draining occur while the receiver is running.
        After the five-second deadline or 24 MiB payload boundary, the diagnostics worker writes the buffer to a
        temporary file, atomically renames it, hashes it and streams it into the ZIP. The five-second mode has
        no payload cap; the 24 MiB mode has an exact raw-payload cap, excluding SDFP framing headers. Bank
        sequence and generation discontinuities, malformed bank sizes and capacity overflow are counted;
        any nonzero loss means the capture is incomplete and must not be labelled lossless.

        This is packed dongle output at the radio stream boundary, not raw USB transfer packets and not the
        legacy unpacked .cs16 IQ format. The raw file SHA-256 is recorded in manifest.json. The status snapshots
        include stream, DSP/decode, fusion queue/overflow, row/field/contribution and frame-gate counters;
        render submissions/swaps and end-to-end latency are captured separately. Per-stage decoder A/B block, decoder A/B line handoff, fusion and frame-output timings include count, average,
        worst, approximate histogram P95 and last observed CPU core. Queue state includes capacity, sampled
        average depth and high-water marks for the bank-to-DSP, DSP-to-decoder and fusion A/B queues. Once-per-second environment samples include per-core frequency and thermal data
        where the OS exposes them. Unsupported fields are explicitly listed in the manifest. Android
        elapsedRealtimeNanos and native steady_clock are distinct clock domains. Internal capture-to-display
        timing is not end-to-end optical latency.
    """.trimIndent() + "\n"

}
