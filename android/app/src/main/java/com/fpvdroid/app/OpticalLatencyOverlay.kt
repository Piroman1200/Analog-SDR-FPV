package com.fpvdroid.app

import android.content.Context
import android.view.Choreographer
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.PorterDuff
import android.graphics.PorterDuffXfermode
import android.graphics.RectF
import android.graphics.drawable.Drawable
import android.graphics.drawable.GradientDrawable
import android.graphics.drawable.InsetDrawable
import android.graphics.drawable.LayerDrawable
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import org.json.JSONObject
import android.view.SurfaceControl
import android.view.View
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.TextView
import kotlin.math.min

internal fun latencyFinalizationFailureSummary(error: Throwable): String =
    "Measurement finalization failed\nReason: ${error.message ?: error.javaClass.simpleName}"

internal fun parseLatencyResultJson(rawResultJson: String): JSONObject = JSONObject(rawResultJson)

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
    private val onExportText: (startedAtWallClockMs: Long, resultText: String) -> Unit,
    private val onFrameCommit: (white: Boolean, requestTimeNs: Long, frameTimeNs: Long, presentationTimeNs: Long, presentFence: Boolean) -> Unit,
) : FrameLayout(context) {
    private var targetWhite = false
    private val target = TargetView(context, ::updateActionTextContrast, onFrameCommit, ::completeRun, ::handleRunError)
    private val instructions = "OPTICAL LOOPBACK TEST\nThe full-screen target alternates black and white at a capped rate of no more than eight state changes per second. Do not use if photosensitive; stop at any time.\nAim the camera at the centre of the screen. Keep the target visible, avoid reflections and hold still. The lower-left live-video inset is masked from the target."
    private var captureSummary = "Selected-output capture: waiting for completed raster frames."
    @Volatile private var generation: Pair<Long, Long>? = null
    private var rowsSeen = 0L
    private var timestampedRows = 0L
    private var sourceTimestampedRows = 0L
    private var completionTimestampedRows = 0L
    private var outputFramesDetected = 0L
    private var rejectedOutputFrames = 0L
    private var frameCallbacks = 0L
    private var frameStarts = 0L
    private var frameContinuations = 0L
    private var rowsSubmitted = 0L
    private var rowsEnqueued = 0L
    private var incompleteFields = 0L
    private var geometryRejects = 0L
    private var identityRejects = 0L
    private var continuationRejects = 0L
    private var queueRejects = 0L
    private var lastReportedFrameCallbacks = -1L
    private var lastReportedCompletedFields = -1L
    private var lastReportedRejectedFields = -1L
    private var frameCommits = 0L
    private var presentFenceCommits = 0L
    private var commitProxyCommits = 0L
    private val requestToVsyncMs = ArrayList<Double>()
    private val vsyncToPresentMs = ArrayList<Double>()
    private var presentationDrops = 0L
    private var lastReportedDropped = -1L
    private var lastReportedPresentationDrops = -1L
    // One timing sample per emitting bank, not per decoded row; aggregation is independently unit-tested.
    private val pipelineSamples = OpticalPipelineAccumulator()
    private val adapterClockSamples = ArrayList<Triple<Double, Double, Double>>() // cumulative sample index, host ns, nominal sample rate
    private var adapterClockGeneration: Long? = null
    private val adapterClockBankKeys = LinkedHashSet<String>()
    @Volatile private var resultDisplayed = false
    private var lastResultUsedPresentFence: Boolean? = null
    private var runStartedWallClockMs = 0L
    private var runStartedElapsedRealtimeMs = 0L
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
        minWidth = dp(128)
        setTextColor(Color.WHITE)
        setShadowLayer(dp(6).toFloat(), 0f, 0f, Color.BLACK)
        gravity = android.view.Gravity.CENTER
        setPadding(dp(36), dp(24), dp(36), dp(24))
        background = actionButton(Color.GREEN, dp(18f))
        isClickable = true
        isFocusable = true
        setOnClickListener {
            if (target.isRunning) {
                cancelCurrentRun()
                return@setOnClickListener
            }
            resultDisplayed = false
            runStartedWallClockMs = System.currentTimeMillis()
            pipelineSamples.clear()
            adapterClockSamples.clear()
            adapterClockGeneration = null
            adapterClockBankKeys.clear()
            requestToVsyncMs.clear()
            vsyncToPresentMs.clear()
            runStartedElapsedRealtimeMs = SystemClock.elapsedRealtime()
            if (!onStartMeasurement()) {
                captureSummary = "Unable to start optical latency measurement. Check that the receiver is open and a decoded output raster is available."
                status.text = "$instructions\n\n$captureSummary"
                return@setOnClickListener
            }
            setRunUi(active = true)
            updateActionTextContrast(false)
            target.startSequence()
            startElapsedTimer()
        }
    }
    private val exit = TextView(context).apply {
        text = "Exit test"
        textSize = 15f
        minWidth = dp(128)
        setTextColor(Color.WHITE)
        gravity = android.view.Gravity.CENTER
        setPadding(dp(36), dp(24), dp(36), dp(24))
        background = actionButton(Color.RED, dp(18f))
        setShadowLayer(dp(2).toFloat(), 0f, 0f, Color.BLACK)
        isClickable = true
        isFocusable = true
        setOnClickListener {
            if (target.isRunning) {
                stopElapsedTimer()
                target.stopSequence()
                updateActionTextContrast(false)
                onAbortMeasurement()
            }
            onExit()
        }
    }
    private val elapsedTime = TextView(context).apply {
        contentDescription = "Latency test elapsed time"
        text = "00:000"
        textSize = 60f
        typeface = android.graphics.Typeface.MONOSPACE
        setTextColor(Color.WHITE)
        setShadowLayer(dp(2).toFloat(), 0f, 0f, Color.BLACK)
        gravity = android.view.Gravity.CENTER
        visibility = GONE
        includeFontPadding = false
    }
    private val controls = LinearLayout(context).apply {
        orientation = LinearLayout.HORIZONTAL
        gravity = android.view.Gravity.CENTER_VERTICAL
        setPadding(dp(6), dp(4), dp(6), dp(4))
        setBackgroundColor(Color.TRANSPARENT)
        addView(start, LinearLayout.LayoutParams(-2, -2))
        addView(exit, LinearLayout.LayoutParams(-2, -2).apply { marginStart = dp(8) })
    }
    init {
        isClickable = true
        addView(target, LayoutParams(-1, -1))
        addView(elapsedTime, LayoutParams(-2, -2, android.view.Gravity.CENTER))
        addView(status, LayoutParams(-1, -2, android.view.Gravity.TOP))
        addView(controls, LayoutParams(-2, -2, android.view.Gravity.BOTTOM or android.view.Gravity.END)
            .apply { rightMargin = dp(16); bottomMargin = dp(18) })
    }

    // Choreographer schedules one update per display vsync, matching the display refresh rate.
    private val elapsedTimerFrameCallback: Choreographer.FrameCallback = Choreographer.FrameCallback {
        if (!target.isRunning || elapsedTime.visibility != VISIBLE) return@FrameCallback
        updateElapsedTimeText()
        Choreographer.getInstance().postFrameCallback(elapsedTimerFrameCallback)
    }

    private fun updateElapsedTimeText() {
        val elapsedMs = (SystemClock.elapsedRealtime() - runStartedElapsedRealtimeMs).coerceAtLeast(0L)
        val seconds = elapsedMs / 1_000L
        val milliseconds = elapsedMs % 1_000L
        elapsedTime.text = String.format(java.util.Locale.US, "%02d:%03d", seconds, milliseconds)
    }

    private fun startElapsedTimer() {
        Choreographer.getInstance().removeFrameCallback(elapsedTimerFrameCallback)
        elapsedTime.visibility = VISIBLE
        updateElapsedTimeText()
        Choreographer.getInstance().postFrameCallback(elapsedTimerFrameCallback)
    }

    private fun stopElapsedTimer() {
        Choreographer.getInstance().removeFrameCallback(elapsedTimerFrameCallback)
        elapsedTime.visibility = GONE
    }

    private fun updateActionTextContrast(targetIsWhite: Boolean) {
        targetWhite = targetIsWhite
        val textColor = if (targetIsWhite) Color.BLACK else Color.WHITE
        start.setTextColor(textColor)
        exit.setTextColor(textColor)
        start.setShadowLayer(0f, 0f, 0f, Color.TRANSPARENT)
        exit.setShadowLayer(0f, 0f, 0f, Color.TRANSPARENT)
        if (!target.isRunning) stopElapsedTimer()
        else if (elapsedTime.visibility != VISIBLE) startElapsedTimer()
    }

    private fun setRunUi(active: Boolean) {
        status.visibility = if (active) GONE else VISIBLE
        start.text = if (active) "Cancel" else "Start"
        start.background = actionButton(if (active) Color.YELLOW else Color.GREEN, dp(18f))
        exit.background = actionButton(Color.RED, dp(18f))
        updateActionTextContrast(targetWhite)
        exit.text = "Exit test"
    }

    /** Half-opacity fill with an opaque border in the same state color. */
    private fun actionButton(color: Int, radiusPx: Float): Drawable =
        GradientDrawable().apply {
            shape = GradientDrawable.RECTANGLE
            cornerRadius = radiusPx
            setColor((color and 0x00ffffff) or 0x80000000.toInt())
            setStroke(dp(2), color)
        }

    private fun cancelCurrentRun() {
        stopElapsedTimer()
        target.stopSequence()
        onAbortMeasurement()
        resultDisplayed = true
        showRunResult("Test cancelled. No latency result was exported.")
    }

    private fun showRunResult(message: String) {
        captureSummary = message
        status.text = message
        setRunUi(active = false)
    }

    private fun handleRunError(message: String) {
        stopElapsedTimer()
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
        start.background = actionButton(Color.GREEN, dp(18f))
        updateActionTextContrast(targetWhite)
        start.isEnabled = true
        start.alpha = 1f
    }

    private fun finishWithFinalizationFailure(error: Exception) {
        captureSummary = latencyFinalizationFailureSummary(error)
        // Finalization failed, but the run completed: restore the controls and save the failure record.
        showRunResult(captureSummary)
        start.text = "Start"
        start.background = actionButton(Color.GREEN, dp(18f))
        start.isEnabled = true
        start.alpha = 1f
        runCatching { onExportText(runStartedWallClockMs, captureSummary) }
            .onFailure { exportError ->
                captureSummary += "\nTXT export failed: ${exportError.message ?: exportError.javaClass.simpleName}"
                status.text = captureSummary
            }
    }

    private fun completeRun(usedPresentFence: Boolean) {
        stopElapsedTimer()
        resultDisplayed = true
        lastResultUsedPresentFence = usedPresentFence
        val result = try {
            parseLatencyResultJson(onFinishMeasurement())
        } catch (error: Exception) {
            // Do not turn malformed native output into an ordinary "not enough data" measurement.
            finishWithFinalizationFailure(error)
            return
        }
        val first = result.optJSONObject("firstChangedRow")
        val full = result.optJSONObject("fullFrame")
        val average = result.optJSONObject("pairedAverage")
        val stats = result.optJSONObject("stats")
        val firstObserved = stats?.optInt("firstObservations") ?: 0
        val fullObserved = stats?.optInt("fullObservations") ?: 0
        val outputFramesDetected = stats?.optLong("outputFramesDetected") ?: 0L
        val rejectedOutputFrames = stats?.optLong("rejectedOutputFrames") ?: 0L
        val frameCallbacks = stats?.optLong("frameCallbacks") ?: 0L
        val frameStarts = stats?.optLong("frameStarts") ?: 0L
        val frameContinuations = stats?.optLong("frameContinuations") ?: 0L
        val rowsSubmitted = stats?.optLong("rowsSubmitted") ?: 0L
        val rowsEnqueued = stats?.optLong("rowsEnqueued") ?: 0L
        val incompleteFields = stats?.optLong("incompleteFields") ?: 0L
        val geometryRejects = stats?.optLong("geometryRejects") ?: 0L
        val identityRejects = stats?.optLong("identityRejects") ?: 0L
        val continuationRejects = stats?.optLong("continuationRejects") ?: 0L
        val queueRejects = stats?.optLong("queueRejects") ?: 0L
        val transitionsRecorded = stats?.optInt("transitionsRecorded") ?: 0
        val transitionsRejected = stats?.optInt("transitionsRejected") ?: 0
        val rejectionReasons = stats?.optJSONObject("rejectionReasons")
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
                "$label: %.1f ms median, %s, n=%d accepted measurement runs; %s; %s; %s",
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
            if (frameCallbacks == 0L) add("no final selected-output FrameSink callbacks reached optical capture")
            else if (outputFramesDetected == 0L) add("FrameSink callbacks arrived, but no complete output field was delivered")
            else if (outputFramesDetected == 1L) add("only one complete output field was delivered; check frame-start/continuation/rejection counters")
            if (frameCallbacks > 0L && rowsEnqueued == 0L) add("FrameSink callbacks arrived but no raster rows entered the optical queue")
            if (incompleteFields > 0L) add("$incompleteFields output fields were interrupted before completion")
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
        val rendererPresentationSummary = when {
            shownPair > 0.0 ->
                "Separate renderer/display diagnostic (concurrent ~1 s window): decoded-row arrival → display-present timing, same-present top/bottom mean %.1f ms (paired p95 %.1f ms); endpoint medians top %.1f ms, bottom %.1f ms%s."
                    .format(java.util.Locale.US, shownPair, shownPairP95, displayTop, displayBottom,
                        if (displayRefresh > 0) " at %.1f Hz".format(java.util.Locale.US, displayRefresh) else "")
            expectedPair > 0.0 ->
                "Separate renderer/display diagnostic (concurrent ~1 s window): estimated decoded-row arrival → compositor/display-present timing, paired top/bottom mean %.1f ms (p95 %.1f ms); endpoint estimates top %.1f ms, bottom %.1f ms%s; no displayed-frame timestamp was available."
                    .format(java.util.Locale.US, expectedPair, expectedPairP95, expectedTop, expectedBottom,
                        if (displayFrontBuffer) " (front-buffer mode)" else "")
            else ->
                "Separate renderer/display diagnostic: unavailable; no display-reported frame timestamp was available."
        }
        captureSummary = buildString {
            append(if (accepted) "Accepted" else "Not enough valid data")
            append('\n')
            append("Optical loopback: target display presentation → decoded selected-output raster at the native FrameSink callback. This is receiver-side delivery latency, not presentation of the received video on the tablet display.\n")
            append(metric("First change", first, firstObserved)).append('\n')
            append(metric("Full-frame change", full, fullObserved)).append('\n')
            append(metric("Paired first/full average", average, minOf(firstObserved, fullObserved))).append('\n')
            append(rendererPresentationSummary).append('\n')
            append("Capture counts: FrameSink callbacks $frameCallbacks (row-zero starts $frameStarts, continuations $frameContinuations); completed output fields $outputFramesDetected; rejected callbacks $rejectedOutputFrames; rows submitted/enqueued $rowsSubmitted/$rowsEnqueued; interrupted fields $incompleteFields; geometry/identity/continuation/queue rejects $geometryRejects/$identityRejects/$continuationRejects/$queueRejects; target transitions recorded $transitionsRecorded / rejected $transitionsRejected; valid first/full observations $firstObserved/$fullObserved; accepted measurement runs $completed.\n")
            append("Clock boundaries: target timestamps are the target overlay's SurfaceFlinger present-fence time or HWUI commit proxy. Receiver timestamps are taken in the native FrameSink callback immediately after the native FrameSink calls g_screen->post(f); this is a renderer-input handoff, not a display-present timestamp, before the renderer thread's EGL submission/swap and before compositor presentation of the received video. Source sample timestamps remain separate optional metadata.\n")
            if (rejectionReasons != null) {
                append("Observation rejection reasons: ")
                append("invalid metadata ").append(rejectionReasons.optInt("invalidMetadata"))
                append(" (missing flags ").append(rejectionReasons.optInt("missingFlags"))
                append(", holdover ").append(rejectionReasons.optInt("holdoverRows"))
                append(", invalid row ").append(rejectionReasons.optInt("invalidRasterRow"))
                append(", invalid parity ").append(rejectionReasons.optInt("invalidFieldParity"))
                append(", invalid receiver timestamp ").append(rejectionReasons.optInt("invalidReceiverTimestamp"))
                append(", invalid source timestamp ").append(rejectionReasons.optInt("invalidSourceTimestamp"))
                append(", invalid completion timestamp ").append(rejectionReasons.optInt("invalidCompletionTimestamp")).append(")")
                append("; source generation changed ").append(rejectionReasons.optInt("sourceGenerationChanged"))
                append(", field order/parity ").append(rejectionReasons.optInt("fieldOrderOrParity"))
                append(", duplicate row ").append(rejectionReasons.optInt("duplicateRow"))
                append(", capacity ").append(rejectionReasons.optInt("capacity"))
                append(", poisoned run ").append(rejectionReasons.optInt("poisonedRun"))
                append("; transition invalid timestamp ").append(rejectionReasons.optInt("invalidTransitionTimestamp"))
                append(", transition order/state ").append(rejectionReasons.optInt("transitionOrderOrState"))
                append(", timestamp source changed ").append(rejectionReasons.optInt("timestampSourceChanged"))
                append(", poisoned transition ").append(rejectionReasons.optInt("poisonedTransition")).append('\n')
            }
            append("Full-frame completion intentionally includes the adjacent opposite-parity field.\n")
            if (!accepted) append("Reason: ").append(failureReasons.joinToString("; ")).append('\n')
            append(if (lastResultUsedPresentFence == true) "Timing source: display presentation" else "Timing source: frame-commit estimate").append('\n')
            append(displayScheduleSummary()).append('\n')
            append(hostPipelineSummary()).append('\n')
            append(adapterClockSummary()).append('\n')
        }
        status.post { if (isAttachedToWindow) showRunResult(captureSummary) }
        start.text = "Start"
        start.background = actionButton(Color.GREEN, dp(18f))
        updateActionTextContrast(targetWhite)
        start.isEnabled = true
        start.alpha = 1f
        runCatching {
            onExportText(runStartedWallClockMs, captureSummary)
        }.onFailure { captureSummary += "\nTXT export failed: ${it.message}" }
    }

    /** Update bounded decoder telemetry; never infer a result from telemetry counts alone. */
    fun updateCapture(json: String): Int {
        val root = JSONObject(json)
        val drainedRows = root.optInt("drainedRows", 0).coerceAtLeast(0)
        val banks = root.optJSONArray("banks")
        val presentations = root.optJSONArray("presentations")
        val dropped = root.optLong("dropped")
        val currentPresentationDrops = root.optLong("presentationDrops")
        val currentFrameCallbacks = root.optLong("frameCallbacks")
        val currentCompletedFields = root.optLong("outputFramesDetected")
        val currentRejectedFields = root.optLong("rejectedOutputFrames")
        val captureCountersChanged = currentFrameCallbacks != lastReportedFrameCallbacks ||
            currentCompletedFields != lastReportedCompletedFields ||
            currentRejectedFields != lastReportedRejectedFields
        // The polling worker may run immediately after a full batch. Once caught up, avoid
        // rebuilding the summary and posting an unchanged TextView update on every idle poll.
        if (!opticalTelemetryHasUpdates(
                drainedRows, banks?.length() ?: 0, presentations?.length() ?: 0,
                dropped, lastReportedDropped, currentPresentationDrops, lastReportedPresentationDrops,
            ) && !captureCountersChanged) return 0
        lastReportedDropped = dropped
        lastReportedPresentationDrops = currentPresentationDrops
        lastReportedFrameCallbacks = currentFrameCallbacks
        lastReportedCompletedFields = currentCompletedFields
        lastReportedRejectedFields = currentRejectedFields
        frameCallbacks = currentFrameCallbacks
        frameStarts = root.optLong("frameStarts")
        frameContinuations = root.optLong("frameContinuations")
        rowsSubmitted = root.optLong("rowsSubmitted")
        rowsEnqueued = root.optLong("rowsEnqueued")
        incompleteFields = root.optLong("incompleteFields")
        geometryRejects = root.optLong("geometryRejects")
        identityRejects = root.optLong("identityRejects")
        continuationRejects = root.optLong("continuationRejects")
        queueRejects = root.optLong("queueRejects")
        outputFramesDetected = currentCompletedFields
        rejectedOutputFrames = currentRejectedFields
        if (drainedRows > 0) {
            val key = root.optLong("streamGeneration") to root.optLong("outputGeneration")
            if (generation != key) {
                generation = key
                rowsSeen = 0
                timestampedRows = 0
                sourceTimestampedRows = 0
                completionTimestampedRows = 0
                pipelineSamples.clear()
                adapterClockSamples.clear()
                adapterClockBankKeys.clear()
            }
            rowsSeen += drainedRows
            timestampedRows += root.optInt("timestampedRows", 0).coerceAtLeast(0)
            sourceTimestampedRows += root.optInt("sourceTimestampedRows", 0).coerceAtLeast(0)
            completionTimestampedRows += root.optInt("completionTimestampedRows", 0).coerceAtLeast(0)
        }
        // Native sends one small record per unique emitting bank, not one JSON object per raster
        // row. The optical analyzer still receives every row directly from the native drain.
        if (banks != null) {
            for (i in 0 until banks.length()) {
                val pipeline = banks.optJSONObject(i) ?: continue
                val bankSequence = pipeline.optLong("bankSequence")
                val bankGeneration = pipeline.optLong("bankGeneration")
                val key = "$bankGeneration:$bankSequence"
                val callback = pipeline.optLong("bankCallbackNs")
                val bankSampleCount = pipeline.optLong("bankSampleCount")
                val sampleRateHz = pipeline.optDouble("sampleRateHz", 0.0)
                if (hasValidMonotonicTimestamp(callback) && bankSequence > 0L && bankSampleCount > 0L && sampleRateHz > 0.0) {
                    if (adapterClockGeneration != bankGeneration) {
                        adapterClockGeneration = bankGeneration
                        adapterClockSamples.clear()
                        adapterClockBankKeys.clear()
                    }
                    if (adapterClockBankKeys.add(key)) {
                        adapterClockSamples.add(Triple(bankSequence.toDouble() * bankSampleCount.toDouble(), callback.toDouble(), sampleRateHz))
                        if (adapterClockSamples.size > 256) adapterClockSamples.removeAt(0)
                        if (adapterClockBankKeys.size > 512) adapterClockBankKeys.remove(adapterClockBankKeys.first())
                    }
                }
                pipelineSamples.add(
                    bankGeneration = bankGeneration, bankSequence = bankSequence,
                    callbackNs = callback, enqueueNs = pipeline.optLong("bankEnqueueNs"),
                    dspDequeueNs = pipeline.optLong("dspDequeueNs"), demodStartNs = pipeline.optLong("demodStartNs"),
                    demodCompleteNs = pipeline.optLong("demodCompleteNs"), decodeEnqueueNs = pipeline.optLong("decodeEnqueueNs"),
                    decodeDequeueNs = pipeline.optLong("decodeDequeueNs"), decodeStartNs = pipeline.optLong("decodeStartNs"),
                    lineCallbackNs = pipeline.optLong("lineCallbackNs"),
                )
            }
        }
        if (presentations != null) {
            frameCommits += presentations.length()
            for (i in 0 until presentations.length()) {
                val event = presentations.optJSONObject(i) ?: continue
                if (event.optBoolean("presentFence")) presentFenceCommits++ else commitProxyCommits++
                val intervals = opticalPresentationIntervals(event.optLong("requestTimeNs"), event.optLong("frameTimeNs"), event.optLong("presentationTimeNs")) ?: continue
                requestToVsyncMs.add(intervals.requestToVsyncMs)
                if (requestToVsyncMs.size > 256) requestToVsyncMs.removeAt(0)
                vsyncToPresentMs.add(intervals.vsyncToPresentMs)
                if (vsyncToPresentMs.size > 256) vsyncToPresentMs.removeAt(0)
            }
        }
        presentationDrops = currentPresentationDrops
        val stageNames = listOf("callback→enqueue", "bank queue", "demod service", "decode queue", "decoder→line callback")
        val stageSummary = stageNames.mapIndexedNotNull { index, name ->
            pipelineSamples.medianMs(index)?.let { "$name %.2f ms".format(java.util.Locale.US, it) }
        }.joinToString(" · ")
        captureSummary = "Selected-output raster telemetry: $rowsSeen rows; " +
            "$frameCallbacks FrameSink callbacks ($frameStarts row-zero starts, $frameContinuations continuations); " +
            "$outputFramesDetected completed fields; $rejectedOutputFrames rejected callbacks; " +
            "$rowsEnqueued/$rowsSubmitted rows enqueued/submitted; $incompleteFields interrupted fields; " +
            "$geometryRejects geometry, $identityRejects identity, $continuationRejects continuation, $queueRejects queue rejects; " +
            "$timestampedRows receiver-timestamped; $sourceTimestampedRows with source timestamps; " +
            "$completionTimestampedRows with completion timestamps; $dropped capture-queue drops. " +
            "$frameCommits target frame commits ($presentFenceCommits present fences, $commitProxyCommits commit proxies); $presentationDrops commit-queue drops. " +
            "Host stages (" + pipelineSamples.size() + " unique emitting banks): " +
            stageSummary.ifEmpty { "unavailable" } + ". " +
            "Native optical analysis consumes every drained line; only compact per-bank timing summaries cross JNI. " +
            "Timestamp source is kept consistent within each run; start a bounded run to calculate an optical-loopback estimate."
        val summary = "$instructions\n\n$captureSummary"
        status.post { if (isAttachedToWindow && !resultDisplayed && !target.isRunning) status.text = summary }
        return drainedRows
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
        val names = listOf("callback→enqueue", "bank queue", "demod service", "decode queue", "decoder→line callback")
        val stages = names.mapIndexedNotNull { index, name ->
            pipelineSamples.medianMs(index)?.let { "$name %.2f ms".format(java.util.Locale.US, it) }
        }
        return "Host pipeline (${pipelineSamples.size()} unique emitting banks): " +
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

    fun stopSequence() {
        stopElapsedTimer()
        target.stopSequence()
    }

    private fun dp(value: Int) = (value * resources.displayMetrics.density + 0.5f).toInt()

    private class TargetView(
        context: Context,
        private val onTargetStateChanged: (Boolean) -> Unit,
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
                // Select the next state before scheduling the vsync callback so request→vsync is measurable.
                val holdRandom = nextRandom()
                val holdMs = 125L + ((holdRandom.toLong() and 0xffffffffL) % 73L)
                val nextWhite = (nextRandom() and 1) != 0
                val requestTimeNs = System.nanoTime()
                Choreographer.getInstance().postFrameCallback { frameTimeNs ->
                    if (!running || !isAttachedToWindow || !callbackGeneration.isCurrent(callbackRunGeneration)) return@postFrameCallback
                    if (nextWhite == white) {
                        scheduleNext(holdMs) // same-state dwell: no display transition to timestamp
                        return@postFrameCallback
                    }
                    white = nextWhite
                    onTargetStateChanged(white)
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
            onTargetStateChanged(false)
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
            onTargetStateChanged(false)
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
            // Increase both limiting dimensions by 25% while preserving the 16:9 feed aspect ratio.
            // Use the same integer geometry as MainActivity.setPreview: the native preview API
            // accepts pixel coordinates, while Canvas accepts floats. Matching the truncation
            // here keeps the transparent aperture and SurfaceView bounds pixel-aligned.
            val iw = min(w * 0.375f, h * 0.575f).toInt().toFloat()
            val ih = (iw * 9f / 16f).toInt().toFloat()
            val margin = dp(16)
            inset.set(margin.toFloat(), h - margin - ih, margin + iw, h - margin)
            canvas.drawRoundRect(inset, dp(8).toFloat(), dp(8).toFloat(), clear)
            canvas.restoreToCount(layer)

            paint.style = Paint.Style.STROKE
            paint.strokeWidth = dp(3).toFloat()
            paint.color = Color.WHITE
            canvas.drawRoundRect(inset, dp(8).toFloat(), dp(8).toFloat(), paint)
            paint.style = Paint.Style.FILL
        }

        private fun dp(value: Int) = (value * resources.displayMetrics.density + 0.5f).toInt()
    }
}