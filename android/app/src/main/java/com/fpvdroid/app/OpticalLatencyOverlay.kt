package com.fpvdroid.app

import android.content.Context
import android.view.Choreographer
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.PorterDuff
import android.graphics.PorterDuffXfermode
import android.graphics.RectF
import android.os.Build
import android.os.Handler
import android.os.Looper
import org.json.JSONObject
import android.view.SurfaceControl
import android.view.View
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.CheckBox
import android.widget.TextView
import kotlin.math.min

internal class OpticalCallbackGeneration {
    private var value = 0L

    fun begin(): Long = ++value
    fun invalidate() { value++ }
    fun isCurrent(candidate: Long): Boolean = candidate == value
}

/**
 * Opt-in optical target preview. The transparent lower-left aperture reveals the native live-video inset.
 *
 * Captures a SurfaceFlinger present-fence signal for each target transition on API 35+ when available. If the
 * device cannot provide a valid fence, the same run falls back to the HWUI frame-commit proxy. Native code refuses
 * to mix timestamp sources in one run. The target uses moderate grey levels on a neutral-grey field to avoid
 * full-screen black/white flashes and reduce glare/reflection sensitivity.
 */
internal class OpticalLatencyOverlay(
    context: Context,
    private val onStartMeasurement: () -> Boolean,
    private val onAbortMeasurement: () -> Unit,
    private val onFinishMeasurement: () -> String,
    private val onReadDisplayLatency: () -> String,
    private val onExit: () -> Unit,
    private val onExportLatency: (startedAtWallClockMs: Long, mode: String, resultJson: String, telemetryJsonl: String?) -> Unit,
    private val onFrameCommit: (white: Boolean, requestTimeNs: Long, frameTimeNs: Long, presentationTimeNs: Long, presentFence: Boolean) -> Unit,
) : FrameLayout(context) {
    private val target = TargetView(context, onFrameCommit, ::completeRun, ::handleRunError)
    private val instructions = "OPTICAL LOOPBACK TEST\nThe full-screen target alternates black and white at a capped rate of no more than eight state changes per second. Do not use if photosensitive; stop at any time.\nAim the camera at the centre of the screen. Keep the target visible, avoid reflections and hold still. The lower-left live-video inset is masked from the target.\n\nThe test finds the parts of the camera image that follow the pattern, so black and white need not be exact. A run is bounded to 112 presented transitions. First-change timing is line-quantized; full-frame completion requires two adjacent opposite-parity fields. API 35+ uses a valid SurfaceFlinger present fence when available and falls back to an explicitly labelled HWUI frame-commit proxy if the fence is unavailable."
    private var captureSummary = "Decoder telemetry: waiting for decoded raster rows."
    @Volatile private var generation: Pair<Long, Long>? = null
    private var rowsSeen = 0L
    private var synchronizedRows = 0L
    private var validPixelRows = 0L
    private var timestampedRows = 0L
    private var frameCommits = 0L
    private var presentFenceCommits = 0L
    private var commitProxyCommits = 0L
    private val requestToVsyncMs = ArrayList<Double>()
    private val vsyncToPresentMs = ArrayList<Double>()
    private var presentationDrops = 0L
    // One timing sample per emitting bank, not per decoded row. Bounded to avoid diagnostic memory growth.
    private val pipelineSamples = LinkedHashMap<String, LongArray>()
    private val adapterClockSamples = ArrayList<Triple<Double, Double, Double>>() // cumulative sample index, host ns, nominal sample rate
    private var adapterClockGeneration: Long? = null
    private val adapterClockBankKeys = LinkedHashSet<String>()
    @Volatile private var resultDisplayed = false
    private var lastResultUsedPresentFence: Boolean? = null
    private var runStartedWallClockMs = 0L
    @Volatile private var saveTelemetry = false
    private val latencyTelemetry = ArrayList<String>(1024)
    private var latencyTelemetryBytes = 0
    private val maxLatencyTelemetryBytes = 2 * 1024 * 1024
    private val maxLatencyTelemetryRecordBytes = 64 * 1024
    private val status = TextView(context).apply {
        text = "$instructions\n\n$captureSummary"
        setTextColor(Color.WHITE)
        textSize = 14f
        setPadding(dp(16), dp(12), dp(16), dp(12))
        setBackgroundColor(0xCC101418.toInt())
    }
    private val start = TextView(context).apply {
        text = "Start"
        textSize = 15f
        setTextColor(Skin.ON_LIGHT)
        gravity = android.view.Gravity.CENTER
        setPadding(dp(18), dp(12), dp(18), dp(12))
        background = rounded(Skin.ACCENT, dp(18f))
        isClickable = true
        isFocusable = true
        setOnClickListener {
            if (target.isRunning) {
                cancelCurrentRun()
                return@setOnClickListener
            }
            resultDisplayed = false
            synchronized(latencyTelemetry) {
                latencyTelemetry.clear()
                latencyTelemetryBytes = 0
            }
            runStartedWallClockMs = System.currentTimeMillis()
            pipelineSamples.clear()
            adapterClockSamples.clear()
            adapterClockGeneration = null
            adapterClockBankKeys.clear()
            requestToVsyncMs.clear()
            vsyncToPresentMs.clear()
            if (!onStartMeasurement()) {
                captureSummary = "The native measurement could not start."
                status.text = "$instructions\n\n$captureSummary"
                return@setOnClickListener
            }
            setRunUi(active = true)
            rate.isEnabled = false
            rate.alpha = 0.65f
            telemetryOption.isEnabled = false
            target.startSequence()
        }
    }
    private var slowRate = false
    private val exit = TextView(context).apply {
        text = "Exit test"
        textSize = 14f
        setTextColor(Color.WHITE)
        gravity = android.view.Gravity.CENTER
        setPadding(dp(14), dp(10), dp(14), dp(10))
        // Keep the Exit control visually stable while the full-screen target alternates.
        // An opaque surface prevents the black/white target from bleeding through the button.
        background = rounded(0xFF303840.toInt(), dp(16f))
        isClickable = true
        isFocusable = true
        setOnClickListener {
            if (target.isRunning) {
                target.stopSequence()
                onAbortMeasurement()
            }
            onExit()
        }
    }
    private val telemetryOption = CheckBox(context).apply {
        text = "Save telemetry in ZIP"
        textSize = 13f
        setTextColor(Color.WHITE)
        isChecked = false
        setOnCheckedChangeListener { _, checked -> saveTelemetry = checked }
        setPadding(dp(8), dp(4), dp(8), dp(4))
        setBackgroundColor(0xAA101418.toInt())
    }
    private val controls = LinearLayout(context).apply {
        orientation = LinearLayout.HORIZONTAL
        gravity = android.view.Gravity.CENTER_VERTICAL
        setPadding(dp(6), dp(4), dp(6), dp(4))
        setBackgroundColor(0xAA101418.toInt())
        addView(start, LinearLayout.LayoutParams(-2, -2))
        addView(exit, LinearLayout.LayoutParams(-2, -2).apply { marginStart = dp(8) })
    }
    private val rate = TextView(context).apply {
        text = "Rate: Standard (≤8 changes/s)"
        textSize = 14f
        setTextColor(Color.WHITE)
        gravity = android.view.Gravity.CENTER
        setPadding(dp(14), dp(10), dp(14), dp(10))
        setBackgroundColor(0xCC303840.toInt())
        isClickable = true
        isFocusable = true
        setOnClickListener {
            if (!isEnabled) return@setOnClickListener
            slowRate = !slowRate
            target.setSlowRate(slowRate)
            text = if (slowRate) "Rate: Slow (≤4 changes/s)" else "Rate: Standard (≤8 changes/s)"
        }
    }
    init {
        isClickable = true
        addView(target, LayoutParams(-1, -1))
        addView(status, LayoutParams(-1, -2, android.view.Gravity.TOP))
        addView(controls, LayoutParams(-2, -2, android.view.Gravity.BOTTOM or android.view.Gravity.END)
            .apply { rightMargin = dp(16); bottomMargin = dp(18) })
        addView(rate, LayoutParams(-2, -2, android.view.Gravity.BOTTOM or android.view.Gravity.END)
            .apply { rightMargin = dp(16); bottomMargin = controlsMinimumHeight() + dp(26) })
        addView(telemetryOption, LayoutParams(-2, -2, android.view.Gravity.BOTTOM or android.view.Gravity.END)
            .apply { rightMargin = dp(16); bottomMargin = controlsMinimumHeight() + dp(26) + dp(48) })
    }

    private fun setRunUi(active: Boolean) {
        status.visibility = if (active) GONE else VISIBLE
        start.text = if (active) "Cancel" else "Start"
        rate.visibility = if (active) GONE else VISIBLE
        telemetryOption.isEnabled = !active
        telemetryOption.visibility = if (active) GONE else VISIBLE
        exit.text = "Exit test"
    }

    private fun controlsMinimumHeight(): Int = dp(54)

    private fun cancelCurrentRun() {
        target.stopSequence()
        onAbortMeasurement()
        resultDisplayed = true
        synchronized(latencyTelemetry) {
            latencyTelemetry.clear()
            latencyTelemetryBytes = 0
        }
        showRunResult("Test cancelled. No latency result was exported.")
        rate.isEnabled = true
        rate.alpha = 1f
        telemetryOption.isEnabled = true
    }

    private fun showRunResult(message: String) {
        captureSummary = message
        status.text = message
        setRunUi(active = false)
    }

    private fun handleRunError(message: String) {
        resultDisplayed = true // keep telemetry refreshes from overwriting the actionable failure
        // Discard any partial native run so retries cannot inherit stale transitions or ROI data.
        onAbortMeasurement()
        captureSummary = message
        // TargetView dispatches all failures on the main looper (its handler, Choreographer,
        // and SurfaceControl executor are main-thread bound). Update synchronously so a detached
        // View.post queue cannot swallow the only actionable failure message.
        if (isAttachedToWindow) {
            showRunResult("Test failed\n\n$captureSummary")
        }
        start.text = "Retry measurement"
        start.background = rounded(Skin.ACCENT, dp(18f))
        start.setTextColor(Skin.ON_LIGHT)
        start.isEnabled = true
        start.alpha = 1f
        rate.isEnabled = true
        rate.alpha = 1f
        telemetryOption.isEnabled = true
    }

    private fun completeRun(usedPresentFence: Boolean) {
        resultDisplayed = true
        lastResultUsedPresentFence = usedPresentFence
        val result = try { JSONObject(onFinishMeasurement()) } catch (_: Exception) { JSONObject() }
        val first = result.optJSONObject("firstChangedRow")
        val full = result.optJSONObject("fullFrame")
        val average = result.optJSONObject("pairedAverage")
        val stats = result.optJSONObject("stats")
        val firstObserved = stats?.optInt("firstObservations") ?: 0
        val fullObserved = stats?.optInt("fullObservations") ?: 0
        fun metric(label: String, value: JSONObject?, observations: Int): String {
            if (value == null || !value.optBoolean("valid")) {
                val reason = when {
                    value?.optBoolean("ambiguous") == true -> "ambiguous sequence correlation"
                    observations < 16 -> "only $observations transitions could be timed; at least 16 are required"
                    else -> "no part of the picture followed the pattern clearly enough"
                }
                return "$label: unavailable — $reason"
            }
            val quality = "match %.1f%%, peak margin %.3f".format(
                value.optDouble("agreement") * 100.0, value.optDouble("peakMargin"))
            val acceptedRuns = value.optInt("samples")
            val dispersion = if (acceptedRuns >= 2)
                "MAD %.1f ms, 95%% robust spread %.1f ms".format(
                    value.optDouble("madMs"), value.optDouble("spread95Ms"))
            else "MAD / spread unavailable (one accepted run)"
            // Keep formatted sub-strings as arguments: interpolating dispersion first would
            // feed its literal "95%" back into String.format as a conversion token.
            val characterization = "baseline MAD %.1f, plateau MAD %.1f, contrast %.1f luma; departure %.1f ms, settled %.1f ms".format(
                java.util.Locale.US, value.optDouble("baselineMad"), value.optDouble("plateauMad"),
                value.optDouble("contrast"), value.optDouble("departureMs"), value.optDouble("settledMs"))
            val warnings = buildList {
                if (value.optBoolean("lowSnr")) add("low SNR")
                if (value.optBoolean("unstablePlateau")) add("unstable post-transition plateau")
                if (value.optBoolean("multipleCrossings")) add("repeated midpoint crossings / flicker")
                if (value.optBoolean("slowRamp")) add("slow transition / long settling tail")
                if (value.optBoolean("ambiguous")) add("ambiguous PRBS correlation")
            }
            val warningText = if (warnings.isEmpty()) "quality checks passed" else "WARNING: " + warnings.joinToString(", ")
            return String.format(
                java.util.Locale.US,
                "$label: %.1f ms median, %s, n=%d accepted runs; %s; %s; %s",
                value.optDouble("medianMs"), dispersion, acceptedRuns, quality, characterization, warningText,
            )
        }
        val accepted = result.optBoolean("accepted")
        val completed = result.optInt("completedRuns")
        val failureReasons = buildList {
            if ((stats?.optInt("linesIn") ?: 0) == 0) add("no decoded video rows reached the measurement")
            if ((stats?.optInt("transitionsRecorded") ?: 0) < 2) add("fewer than two valid display presentation timestamps were recorded")
            if ((stats?.optInt("transitionsRejected") ?: 0) > 0) add("one or more presentation timestamps were rejected (ordering or timestamp-source mismatch)")
            if ((stats?.optInt("invalidatedRuns") ?: 0) > 0) add("the video source or decoder restarted during the run")
            if ((stats?.optLong("lineQueueDrops") ?: 0L) > 0L) add("decoder telemetry dropped ${stats?.optLong("lineQueueDrops")} rows; repeat the test with lower device load")
            if (first?.optBoolean("valid") != true && firstObserved < 16) add("first-change path timed $firstObserved/16 transitions")
            if (full?.optBoolean("valid") != true && fullObserved < 16) add("full-frame path timed $fullObserved/16 transitions")
            if (isEmpty()) add("the optical sequence did not produce a unique correlation peak")
        }
        val displayLatency = try { JSONObject(onReadDisplayLatency()) } catch (_: Exception) { JSONObject() }
        val displayTop = displayLatency.optDouble("shown_top_ms", 0.0)
        val displayBottom = displayLatency.optDouble("shown_bottom_ms", 0.0)
        val expectedTop = displayLatency.optDouble("expected_top_ms", 0.0)
        val expectedBottom = displayLatency.optDouble("expected_bottom_ms", 0.0)
        val displayFrontBuffer = displayLatency.optBoolean("front")
        val displayRefresh = displayLatency.optDouble("refresh_hz", 0.0)
        val shownPair = displayLatency.optDouble("shown_pair_ms", 0.0)
        val shownPairP95 = displayLatency.optDouble("shown_pair_p95_ms", 0.0)
        val expectedPair = displayLatency.optDouble("expected_pair_ms", 0.0)
        val expectedPairP95 = displayLatency.optDouble("expected_pair_p95_ms", 0.0)
        val receivedPresentationSummary = when {
            shownPair > 0.0 ->
                "Received video SurfaceView → display (concurrent ~1 s window): same-present top/bottom mean %.1f ms (paired p95 %.1f ms); independent endpoint medians top %.1f ms, bottom %.1f ms%s."
                    .format(java.util.Locale.US, shownPair, shownPairP95, displayTop, displayBottom,
                        if (displayRefresh > 0) " at %.1f Hz" .format(java.util.Locale.US, displayRefresh) else "")
            expectedPair > 0.0 ->
                "Received video SurfaceView → display (concurrent ~1 s window): per-present compositor/front-buffer estimate, paired top/bottom mean %.1f ms (p95 %.1f ms); independent endpoint estimates top %.1f ms, bottom %.1f ms%s; no per-frame displayed timestamp was available."
                    .format(java.util.Locale.US, expectedPair, expectedPairP95, expectedTop, expectedBottom,
                        if (displayFrontBuffer) " (front-buffer mode)" else "")
            else ->
                "Received video SurfaceView → display: unavailable in the concurrent latency window; no display-reported frame timestamp was available."
        }
        captureSummary = buildString {
            append(if (accepted) "Run accepted ($completed completed).\n" else "Run rejected. " + failureReasons.joinToString("; ") + ".\n")
            append(metric("First changed row (line-quantized)", first, firstObserved)).append('\n')
            append(metric("Full frame (two opposite-parity fields)", full, fullObserved)).append('\n')
            append(metric("Paired first/full average", average, minOf(firstObserved, fullObserved))).append('\n')
            append(receivedPresentationSummary).append('\n')
            append("Full frame is about one video frame later than first change (PAL 40 ms, NTSC 33 ms). Compare a first-visible-change camera count with First changed row. Both end at the decoder line timestamp, not at display of the received picture.\n")
            val timestampSource = if (lastResultUsedPresentFence == true)
                "SurfaceFlinger present-fence timestamp (compositor presentation proxy)"
            else "HWUI frame-commit proxy"
            append("Timestamp: $timestampSource; not a direct panel-pixel photodiode measurement. Scope: optical loopback.\n")
            append("Absolute adapter/acquisition clock offset remains uncalibrated; the rate fit below does not remove USB transport delay.\n")
            append(displayScheduleSummary()).append('\n')
            append(hostPipelineSummary()).append('\n')
            append(adapterClockSummary()).append('\n')
        }
        status.post { if (isAttachedToWindow) showRunResult(captureSummary) }
        start.text = "Start"
        start.background = rounded(Skin.ACCENT, dp(18f))
        start.setTextColor(Skin.ON_LIGHT)
        start.isEnabled = true
        start.alpha = 1f
        rate.isEnabled = true
        rate.alpha = 1f
        telemetryOption.isEnabled = true
        val telemetry = if (saveTelemetry) synchronized(latencyTelemetry) {
            latencyTelemetry.joinToString(separator = "", postfix = "")
        } else null
        runCatching {
            onExportLatency(runStartedWallClockMs, "optical-loopback", result.toString(2), telemetry)
        }.onFailure { captureSummary += "\nZIP export failed: ${it.message}" }
    }

    /** Update bounded decoder telemetry; never infer a result from telemetry counts alone. */
    fun updateCapture(json: String) {
        if (saveTelemetry && target.isRunning) {
            // Bound both record count and encoded bytes: a count-only cap can still retain
            // arbitrarily large JSON batches and turn optional diagnostics into memory pressure.
            val record = JSONObject(json).toString() + "\n"
            val recordBytes = record.toByteArray(Charsets.UTF_8).size
            if (recordBytes <= maxLatencyTelemetryRecordBytes) synchronized(latencyTelemetry) {
                if (latencyTelemetry.size < 1024 && latencyTelemetryBytes + recordBytes <= maxLatencyTelemetryBytes) {
                    latencyTelemetry.add(record)
                    latencyTelemetryBytes += recordBytes
                }
            }
        }
        val root = JSONObject(json)
        val rows = root.optJSONArray("rows")
        if (rows != null) {
            for (i in 0 until rows.length()) {
                val row = rows.optJSONObject(i) ?: continue
                val key = row.optLong("streamGeneration") to row.optLong("decoderGeneration")
                if (generation != key) {
                    // Native code discards a run that spans a source or decoder restart.
                    generation = key
                    rowsSeen = 0
                    synchronizedRows = 0
                    validPixelRows = 0
                    timestampedRows = 0
                    pipelineSamples.clear()
                }
                val flags = row.optInt("flags")
                rowsSeen++
                if ((flags and 0x04) != 0 && (flags and 0x08) == 0) synchronizedRows++
                if ((flags and 0x10) != 0) validPixelRows++
                if ((flags and 0x60) == 0x60) timestampedRows++
                val pipeline = row.optJSONObject("pipeline")
                if (pipeline != null) {
                    val bankSequence = pipeline.optLong("bankSequence")
                    val bankGeneration = pipeline.optLong("bankGeneration")
                    val key = "$bankGeneration:$bankSequence"
                    if (!pipelineSamples.containsKey(key)) {
                        val callback = pipeline.optLong("bankCallbackNs")
                        val bankSampleCount = pipeline.optLong("bankSampleCount")
                        val sampleRateHz = pipeline.optDouble("sampleRateHz", 0.0)
                        if (callback > 0L && bankSequence > 0L && bankSampleCount > 0L && sampleRateHz > 0.0) {
                            if (adapterClockGeneration != bankGeneration) {
                                adapterClockGeneration = bankGeneration
                                adapterClockSamples.clear()
                                adapterClockBankKeys.clear()
                            }
                            if (adapterClockBankKeys.add(key)) {
                                adapterClockSamples.add(Triple(
                                    bankSequence.toDouble() * bankSampleCount.toDouble(),
                                    callback.toDouble(), sampleRateHz,
                                ))
                                if (adapterClockSamples.size > 256) adapterClockSamples.removeAt(0)
                                if (adapterClockBankKeys.size > 512) adapterClockBankKeys.remove(adapterClockBankKeys.first())
                            }
                        }
                        val enqueue = pipeline.optLong("bankEnqueueNs")
                        val dsp = pipeline.optLong("dspDequeueNs")
                        val demodStart = pipeline.optLong("demodStartNs")
                        val demodEnd = pipeline.optLong("demodCompleteNs")
                        val decodeEnqueue = pipeline.optLong("decodeEnqueueNs")
                        val decodeDequeue = pipeline.optLong("decodeDequeueNs")
                        val decodeStart = pipeline.optLong("decodeStartNs")
                        val lineCallback = pipeline.optLong("lineCallbackNs")
                        val intervals = longArrayOf(
                            enqueue - callback, dsp - enqueue, demodEnd - demodStart,
                            decodeDequeue - decodeEnqueue, lineCallback - decodeStart,
                        )
                        if (intervals.all { it > 0L }) {
                            pipelineSamples[key] = intervals
                            if (pipelineSamples.size > 256) pipelineSamples.remove(pipelineSamples.keys.first())
                        }
                    }
                }
            }
        }
        val presentations = root.optJSONArray("presentations")
        if (presentations != null) {
            frameCommits += presentations.length()
            for (i in 0 until presentations.length()) {
                val event = presentations.optJSONObject(i) ?: continue
                if (event.optBoolean("presentFence")) presentFenceCommits++ else commitProxyCommits++
                val requestToVsync = event.optDouble("requestToVsyncMs", Double.NaN)
                val vsyncToPresent = event.optDouble("vsyncToPresentMs", Double.NaN)
                if (requestToVsync.isFinite() && requestToVsync >= 0.0) {
                    requestToVsyncMs.add(requestToVsync)
                    if (requestToVsyncMs.size > 256) requestToVsyncMs.removeAt(0)
                }
                if (vsyncToPresent.isFinite() && vsyncToPresent >= 0.0) {
                    vsyncToPresentMs.add(vsyncToPresent)
                    if (vsyncToPresentMs.size > 256) vsyncToPresentMs.removeAt(0)
                }
            }
        }
        presentationDrops = root.optLong("presentationDrops")
        val dropped = root.optLong("dropped")
        fun stageMedian(index: Int): Double? {
            val values = pipelineSamples.values.map { it[index] }.sorted()
            if (values.isEmpty()) return null
            val middle = values.size / 2
            val ns = if (values.size % 2 == 0)
                (values[middle - 1].toDouble() + values[middle].toDouble()) * 0.5
            else values[middle].toDouble()
            return ns / 1e6
        }
        val stageNames = listOf("callback→enqueue", "bank queue", "demod service", "decode queue", "decoder→line callback")
        val stageSummary = stageNames.mapIndexedNotNull { index, name ->
            stageMedian(index)?.let { "$name %.2f ms".format(java.util.Locale.US, it) }
        }.joinToString(" · ")
        captureSummary = "Decoder raster telemetry (all lines, 32 horizontal bins): $rowsSeen rows; " +
            "$synchronizedRows sync-locked; $validPixelRows with valid pixels; " +
            "$timestampedRows with both decoder timestamps; $dropped decoder drops. " +
            "$frameCommits target frame commits ($presentFenceCommits present fences, $commitProxyCommits commit proxies); $presentationDrops commit-queue drops. " +
            "Host stages (${pipelineSamples.size} unique banks): ${stageSummary.ifEmpty { "unavailable" }}. " +
            "Timestamp source is kept consistent within each run; start a bounded run to calculate an optical-loopback estimate."
        val summary = "$instructions\n\n$captureSummary"
        status.post { if (isAttachedToWindow && !resultDisplayed && !target.isRunning) status.text = summary }
    }

    private fun adapterClockSummary(): String {
        if (adapterClockSamples.size < 8) {
            return "Adapter sample-clock fit: unavailable (need at least 8 paired bank/host timestamps)."
        }
        val originX = adapterClockSamples.first().first
        val originY = adapterClockSamples.first().second
        val xs = adapterClockSamples.map { it.first - originX }
        val ys = adapterClockSamples.map { it.second - originY }
        val meanX = xs.average()
        val meanY = ys.average()
        var covariance = 0.0
        var variance = 0.0
        for (i in xs.indices) {
            val dx = xs[i] - meanX
            covariance += dx * (ys[i] - meanY)
            variance += dx * dx
        }
        if (variance <= 0.0) return "Adapter sample-clock fit: unavailable (bank sample index did not advance)."
        val slopeNsPerSample = covariance / variance
        val nominalRate = adapterClockSamples.map { it.third }.sorted()[adapterClockSamples.size / 2]
        val nominalNsPerSample = 1e9 / nominalRate
        val ppm = (slopeNsPerSample / nominalNsPerSample - 1.0) * 1e6
        val residuals = xs.indices.map { ys[it] - (meanY + slopeNsPerSample * (xs[it] - meanX)) }.sorted()
        val center = residuals[residuals.size / 2]
        val deviations = residuals.map { kotlin.math.abs(it - center) }.sorted()
        val madMs = deviations[deviations.size / 2] / 1e6
        return ("Adapter sample-clock/host fit: %.1f ppm from nominal %.2f MS/s, residual MAD %.3f ms (n=%d). " +
            "This estimates relative sample-rate drift only; USB delivery jitter remains in the residuals. No absolute acquisition offset is inferred or corrected.")
            .format(java.util.Locale.US, ppm, nominalRate / 1e6, madMs, adapterClockSamples.size)
    }

    private fun hostPipelineSummary(): String {
        fun median(index: Int): Double? {
            val values = pipelineSamples.values.map { it[index] }.sorted()
            if (values.isEmpty()) return null
            val middle = values.size / 2
            val ns = if (values.size % 2 == 0)
                (values[middle - 1].toDouble() + values[middle].toDouble()) * 0.5
            else values[middle].toDouble()
            return ns / 1e6
        }
        val names = listOf("callback→enqueue", "bank queue", "demod service", "decode queue", "decoder→line callback")
        val stages = names.mapIndexedNotNull { index, name ->
            median(index)?.let { "$name %.2f ms".format(java.util.Locale.US, it) }
        }
        return "Host pipeline (${pipelineSamples.size} unique emitting banks): " +
            stages.ifEmpty { listOf("timings unavailable") }.joinToString(" · ") +
            ". Host durations are diagnostic only; not added to source-time latency."
    }

    private fun displayScheduleSummary(): String {
        fun median(values: List<Double>): Double? {
            if (values.isEmpty()) return null
            val sorted = values.sorted()
            val middle = sorted.size / 2
            return if (sorted.size % 2 == 0) (sorted[middle - 1] + sorted[middle]) * 0.5 else sorted[middle]
        }
        val request = median(requestToVsyncMs)
        val present = median(vsyncToPresentMs)
        return "Target display scheduling: request→vsync " +
            (request?.let { "%.2f ms (n=%d)".format(java.util.Locale.US, it, requestToVsyncMs.size) } ?: "unavailable") +
            "; vsync→present " +
            (present?.let { "%.2f ms (n=%d)".format(java.util.Locale.US, it, vsyncToPresentMs.size) } ?: "unavailable") +
            ". Present time is a compositor/commit proxy, not panel-photon timing."
    }

    fun updateCaptureError() {
        captureSummary = "Decoder telemetry unavailable; no latency result is produced."
        status.post { if (isAttachedToWindow && !target.isRunning) showRunResult("Decoder error\n\n$captureSummary") }
    }

    fun stopSequence() { target.stopSequence() }

    private fun dp(value: Int) = (value * resources.displayMetrics.density + 0.5f).toInt()

    private class TargetView(
        context: Context,
        private val onFrameCommit: (Boolean, Long, Long, Long, Boolean) -> Unit,
        private val onRunComplete: (usedPresentFence: Boolean) -> Unit,
        private val onRunError: (String) -> Unit,
    ) : View(context) {
        private val handler = Handler(Looper.getMainLooper())
        private val paint = Paint(Paint.ANTI_ALIAS_FLAG)
        private val clear = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            xfermode = PorterDuffXfermode(PorterDuff.Mode.CLEAR)
        }
        private val inset = RectF()
        private var white = false
        private var running = false
        val isRunning: Boolean get() = running
        private var slowRate = false
        private var rng = 0x6D2B79F5
        private var acceptedTransitions = 0
        private val callbackGeneration = OpticalCallbackGeneration()
        private var activeGeneration = 0L
        private var nextTransitionId = 0L
        private var pendingTransitionId = 0L
        private var sequencePresentFence: Boolean? = null
        private var pendingSurfaceTransaction: SurfaceControl.Transaction? = null
        private val transitionWatchdog = Runnable {
            if (running && pendingTransitionId != 0L) {
                failRun("Presentation callback timed out. No latency result was produced; check display acceleration and retry.")
            }
        }
        // Some devices/test environments never dispatch the first Choreographer or frame-commit
        // callback. Bound that startup phase too; otherwise the UI can remain in "Aligning" forever.
        private val startupWatchdog = Runnable {
            if (running && acceptedTransitions == 0 && pendingTransitionId == 0L) {
                failRun("The display did not deliver an initial presentation callback. No latency result was produced; check hardware acceleration and retry.")
            }
        }
        private val requiredTransitions = 112
        private val transition = object : Runnable {
            override fun run() {
                if (!running || !isAttachedToWindow) return
                if (!isHardwareAccelerated) {
                    failRun("The optical target requires Android hardware acceleration. No latency result was produced.")
                    return
                }
                // Select the next state now, then timestamp the next vsync and its presentation.
                // This gives request→vsync and vsync→present separate, monotonic intervals.
                val callbackRunGeneration = activeGeneration
                // Match OpticalTransitionSequence::next(): one xorshift draw for the
                // dwell, then a second draw for the next state. Keep unsigned modulo
                // semantics identical to the native uint32_t implementation.
                val holdRandom = nextRandom()
                val baseHoldMs = 125L + ((holdRandom.toLong() and 0xffffffffL) % 73L)
                val holdMs = if (slowRate) baseHoldMs * 2L else baseHoldMs
                val nextWhite = (nextRandom() and 1) != 0
                val requestTimeNs = System.nanoTime()
                Choreographer.getInstance().postFrameCallback { frameTimeNs ->
                    if (!running || !isAttachedToWindow || !callbackGeneration.isCurrent(callbackRunGeneration)) return@postFrameCallback
                    if (nextWhite == white) {
                        scheduleNext(holdMs) // same-state dwell: no display transition to timestamp
                        return@postFrameCallback
                    }
                    white = nextWhite
                    val committedState = white
                    // minSdk is 29: registerFrameCommitCallback is available on every supported device.
                    val transitionId = ++nextTransitionId
                    pendingTransitionId = transitionId
                    handler.removeCallbacks(transitionWatchdog)
                    handler.postDelayed(transitionWatchdog, 2_000L)
                    fun accepted(presentationTimeNs: Long, presentFence: Boolean) {
                        if (!running || !isAttachedToWindow || !callbackGeneration.isCurrent(callbackRunGeneration) || pendingTransitionId != transitionId) return
                        pendingTransitionId = 0L
                        handler.removeCallbacks(transitionWatchdog)
                        if (sequencePresentFence != null && sequencePresentFence != presentFence) {
                            failRun("Display presentation timestamp source changed during this run. The mixed-source sample was discarded; retry the measurement.")
                            return
                        }
                        sequencePresentFence = presentFence
                        handler.removeCallbacks(startupWatchdog)
                        onFrameCommit(committedState, requestTimeNs, frameTimeNs, presentationTimeNs, presentFence)
                        acceptedTransitions++
                        if (acceptedTransitions >= requiredTransitions) {
                            running = false
                            onRunComplete(sequencePresentFence == true)
                        } else scheduleNext(holdMs)
                    }

                    // API 35 exposes a SurfaceFlinger transaction-completed callback and present
                    // fence. Apply a no-op transaction atomically with this View hierarchy draw:
                    // its fence signal is the compositor presentation time for the target frame.
                    // If the device/API cannot provide a valid fence, retain the explicit HWUI
                    // commit proxy. Native code rejects runs that mix the two timestamp sources.
                    // Select one presentation source on the first accepted transition and keep it for the run.
                    // Once HWUI is selected, do not probe SurfaceFlinger again on later transitions.
                    if (Build.VERSION.SDK_INT >= 35 && sequencePresentFence != false) {
                        val root = rootSurfaceControl
                        if (root != null) {
                            val transaction = SurfaceControl.Transaction()
                            transaction.addTransactionCompletedListener(context.mainExecutor) { stats ->
                                val fence = stats.presentFence
                                val presentNs = try {
                                    if (fence.isValid) fence.signalTime else -1L
                                } catch (_: Exception) {
                                    -1L
                                } finally {
                                    fence.close()
                                    if (pendingSurfaceTransaction === transaction) {
                                        pendingSurfaceTransaction = null
                                        transaction.close()
                                    }
                                }
                                if (!callbackGeneration.isCurrent(callbackRunGeneration) || !running || !isAttachedToWindow) return@addTransactionCompletedListener
                                // Fence APIs use Long.MAX_VALUE for a still-pending signal time.
                                // Treat that sentinel as unavailable rather than a real monotonic timestamp.
                                if (presentNs > 0L && presentNs < Long.MAX_VALUE) {
                                    accepted(presentNs, true)
                                } else if (sequencePresentFence == true) {
                                    // This run already committed to SurfaceFlinger timestamps. Do not switch
                                    // providers mid-sample: discard the run rather than mixing fence and HWUI time.
                                    failRun("SurfaceFlinger presentation timestamps became unavailable during this run. The sample was discarded; retry the measurement.")
                                } else {
                                    // No provider has been selected yet. Use a real HWUI frame-commit callback
                                    // for this transition, then pin the entire run to that source.
                                    viewTreeObserver.registerFrameCommitCallback {
                                        if (!running || !isAttachedToWindow || !callbackGeneration.isCurrent(callbackRunGeneration)) return@registerFrameCommitCallback
                                        accepted(System.nanoTime(), false)
                                    }
                                    postInvalidateOnAnimation()
                                }
                            }
                            pendingSurfaceTransaction = transaction
                            if (root.applyTransactionOnDraw(transaction)) {
                                postInvalidateOnAnimation()
                                return@postFrameCallback
                            }
                            closePendingSurfaceTransaction()
                        }
                    }

                    if (sequencePresentFence == true) {
                        // The selected SurfaceFlinger provider could not be scheduled for this transition.
                        // Never fall through to an HWUI callback after a fence-backed run has begun.
                        failRun("SurfaceFlinger presentation timestamps became unavailable during this run. The sample was discarded; retry the measurement.")
                        return@postFrameCallback
                    }
                    viewTreeObserver.registerFrameCommitCallback {
                        if (!running || !isAttachedToWindow || !callbackGeneration.isCurrent(callbackRunGeneration)) return@registerFrameCommitCallback
                        accepted(System.nanoTime(), false)
                    }
                    postInvalidateOnAnimation()
                }
            }
        }

        private fun nextRandom(): Int {
            rng = rng xor (rng shl 13)
            rng = rng xor (rng ushr 17)
            rng = rng xor (rng shl 5)
            return rng
        }

        private fun scheduleNext(holdMs: Long) {
            if (running) handler.postDelayed(transition, holdMs)
        }

        fun setSlowRate(slow: Boolean) {
            if (!running) slowRate = slow
        }

        fun startSequence() {
            if (running) return
            running = true
            activeGeneration = callbackGeneration.begin()
            pendingTransitionId = 0L
            sequencePresentFence = null
            handler.removeCallbacks(transitionWatchdog)
            handler.removeCallbacks(startupWatchdog)
            handler.postDelayed(startupWatchdog, 2_000L)
            rng = 0x6D2B79F5
            white = false
            invalidate()
            acceptedTransitions = 0
            handler.removeCallbacks(transition)
            handler.postDelayed(transition, 350L)
        }

        private fun closePendingSurfaceTransaction() {
            val transaction = pendingSurfaceTransaction ?: return
            pendingSurfaceTransaction = null
            transaction.close()
        }

        private fun failRun(message: String) {
            if (!running) return
            running = false
            callbackGeneration.invalidate()
            closePendingSurfaceTransaction()
            pendingTransitionId = 0L
            handler.removeCallbacks(transition)
            handler.removeCallbacks(transitionWatchdog)
            handler.removeCallbacks(startupWatchdog)
            onRunError(message)
        }

        fun stopSequence(): Boolean {
            val usedPresentFence = sequencePresentFence == true
            running = false
            callbackGeneration.invalidate()
            closePendingSurfaceTransaction()
            pendingTransitionId = 0L
            handler.removeCallbacks(transition)
            handler.removeCallbacks(transitionWatchdog)
            handler.removeCallbacks(startupWatchdog)
            white = false
            invalidate()
            return usedPresentFence
        }

        override fun onDraw(canvas: Canvas) {
            super.onDraw(canvas)
            val w = width.toFloat()
            val h = height.toFloat()
            // Isolate CLEAR to this view's layer so the native SurfaceView remains visible through the inset.
            val layer = canvas.saveLayer(0f, 0f, w, h, null)
            canvas.drawColor(if (white) Color.WHITE else Color.BLACK)
            val iw = min(w * 0.30f, h * 0.46f)
            val ih = iw * 9f / 16f
            val margin = dp(16)
            inset.set(margin.toFloat(), h - margin - ih, margin + iw, h - margin)
            canvas.drawRoundRect(inset, dp(8).toFloat(), dp(8).toFloat(), clear)
            canvas.restoreToCount(layer)

            paint.style = Paint.Style.STROKE
            paint.strokeWidth = dp(3).toFloat()
            paint.color = Color.WHITE
            canvas.drawRoundRect(inset, dp(8).toFloat(), dp(8).toFloat(), paint)
            paint.style = Paint.Style.FILL
            paint.color = if (white) Color.BLACK else Color.WHITE
            paint.textSize = dp(16).toFloat()
            canvas.drawText(if (running) "PRBS target preview" else "Static target", dp(18).toFloat(),
                h - dp(22).toFloat(), paint)
        }

        private fun dp(value: Int) = (value * resources.displayMetrics.density + 0.5f).toInt()
    }
}