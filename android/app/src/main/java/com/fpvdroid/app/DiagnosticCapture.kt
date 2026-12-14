package com.fpvdroid.app

import android.content.Context
import android.os.Build
import android.os.Handler
import android.os.HandlerThread
import org.json.JSONObject
import java.io.File
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.TimeZone

/**
 * Opt-in, bounded field capture. Native Recording writes the raw antenna lanes; this class writes
 * synchronized host/radio context beside them without adding work to the DSP or decoder threads.
 */
internal class DiagnosticCapture(
    private val context: Context,
    private val engine: Engine,
    private val settings: Settings,
) {
    private val worker = HandlerThread("diagnostic-capture").apply { start() }
    private val handler = Handler(worker.looper)

    fun start(durationSeconds: Double = DURATION_SECONDS): String? {
        if (!durationSeconds.isFinite() || durationSeconds <= 0.0 || durationSeconds > DURATION_SECONDS) {
            worker.quitSafely()
            return null
        }
        val directory = context.dataDir()
        if (!directory.exists() && !directory.mkdirs()) {
            worker.quitSafely()
            return null
        }
        val stamp = SimpleDateFormat("yyyyMMdd-HHmmss-SSS", Locale.US).format(Date())
        var prefix = File(directory, "diag-" + stamp).absolutePath
        var manifest = File(prefix + ".session.json")
        var suffix = 1
        while (!manifest.createNewFile()) {
            prefix = File(directory, "diag-" + stamp + "-" + suffix++).absolutePath
            manifest = File(prefix + ".session.json")
        }
        val telemetry = File(prefix + ".telemetry.jsonl")
        val startNs = System.nanoTime()
        val endNs = startNs + (durationSeconds * 1e9).toLong()

        return try {
            val initialStatus = JSONObject(engine.status())
            val session = JSONObject()
                .put("format", "fpvdroid-diagnostic-session-v1")
                .put("created_utc", utcNow())
                .put("duration_seconds", durationSeconds)
                .put("telemetry_interval_ms", SAMPLE_INTERVAL_MS)
                .put("host_clock", "System.nanoTime / CLOCK_MONOTONIC")
                .put("device_manufacturer", Build.MANUFACTURER)
                .put("device_model", Build.MODEL)
                .put("device", Build.DEVICE)
                .put("board", Build.BOARD)
                .put("android_release", Build.VERSION.RELEASE)
                .put("android_sdk", Build.VERSION.SDK_INT)
                .put("build_fingerprint", Build.FINGERPRINT)
                .put("app_version", context.packageManager.getPackageInfo(context.packageName, 0).versionName ?: "unknown")
                .put("radio_status_at_start", initialStatus)
                .put("settings", JSONObject()
                    .put("channel_mhz", settings.channelMhz)
                    .put("band", settings.band.toString())
                    .put("hdzero", settings.hdzero)
                    .put("rate_msps_requested", if (settings.rate40) 40 else 20)
                    .put("diversity", settings.diversity.name)
                    .put("gain_auto", settings.gainAuto)
                    .put("gain_db", settings.gainDb.toDouble())
                    .put("offset_tuning", settings.offsetTune)
                    .put("blind_spot_repair", settings.blindSpotRepair)
                    .put("luma_comb", settings.comb)
                    .put("smooth_lines", settings.smoothLines)
                    .put("vsync", settings.vsync))
                .put("files", JSONObject()
                    .put("path_a_iq", File(prefix + ".cs16").name)
                    .put("path_b_iq", File(prefix + "_b.cs16").name)
                    .put("iq_format", "interleaved signed int16 I,Q; little-endian on Android")
                    .put("iq_scale", 16)
                    .put("radio_metadata", File(prefix + ".json").name)
                    .put("bank_index_csv", File(prefix + "_banks.csv").name)
                    .put("telemetry", telemetry.name))
                .put("notes", "A and B are same-frequency antenna observations from one RTL8812BU adapter, not independent tuners. Path B is present only if the adapter exposes it and the file could be opened.")
            manifest.writeText(session.toString(2) + "\n")

            // Native recording starts on the next watched bank and writes both raw paths for the requested
            // sample duration. Telemetry uses the host monotonic clock for cross-file correlation.
            engine.record(durationSeconds, prefix)
            telemetry.writeText("")
            val sampler = object : Runnable {
                override fun run() {
                    val nowNs = System.nanoTime()
                    try {
                        val sample = JSONObject()
                            .put("host_monotonic_ns", nowNs)
                            .put("utc", utcNow())
                            .put("status", JSONObject(engine.status()))
                        telemetry.appendText(sample.toString() + "\n")
                    } catch (e: Exception) {
                        telemetry.appendText(JSONObject()
                            .put("host_monotonic_ns", nowNs)
                            .put("utc", utcNow())
                            .put("telemetry_error", e.toString()).toString() + "\n")
                    }
                    if (nowNs < endNs) handler.postDelayed(this, SAMPLE_INTERVAL_MS)
                    else {
                        engine.log("diagnostic: telemetry complete -> " + telemetry.name)
                        worker.quitSafely()
                    }
                }
            }
            handler.post(sampler)
            engine.log("diagnostic: started " + durationSeconds + "s capture -> " + prefix)
            prefix
        } catch (e: Exception) {
            worker.quitSafely()
            engine.log("diagnostic: could not start capture (" + e + ")")
            null
        }
    }

    private fun utcNow(): String =
        SimpleDateFormat("yyyy-MM-dd'T'HH:mm:ss.SSS'Z'", Locale.US).apply {
            timeZone = TimeZone.getTimeZone("UTC")
        }.format(Date())

    companion object {
        const val DURATION_SECONDS = 30.0
        private const val SAMPLE_INTERVAL_MS = 250L
    }
}
