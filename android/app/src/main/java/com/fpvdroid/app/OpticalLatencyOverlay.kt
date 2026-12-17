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
    private val onExit: () -> Unit,
    private val onExportLatency: (startedAtWallClockMs: Long, mode: String, resultJson: String, telemetryJsonl: String?) -> Unit,
    private val onFrameCommit: (white: Boolean, frameTimeNs: Long, presentationTimeNs: Long, presentFence: Boolean) -> Unit,
) : FrameLayout(context) {
    private var targetWhite = false
    private val target = TargetView(context, ::updateActionTextContrast, onFrameCommit, ::completeRun, ::handleRunError)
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
    private var presentationDrops = 0L
    @Volatile private var resultDisplayed = false
    private var lastResultUsedPresentFence: Boolean? = null
    private var runStartedWallClockMs = 0L
    private var runStartedElapsedRealtimeMs = 0L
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
        setTextColor(Color.WHITE)
        setShadowLayer(dp(2).toFloat(), 0f, 0f, Color.BLACK)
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
            synchronized(latencyTelemetry) {
                latencyTelemetry.clear()
                latencyTelemetryBytes = 0
            }
            runStartedWallClockMs = System.currentTimeMillis()
            runStartedElapsedRealtimeMs = SystemClock.elapsedRealtime()
            if (!onStartMeasurement()) {
                captureSummary = "The native measurement could not start."
                status.text = "$instructions\n\n$captureSummary"
                return@setOnClickListener
            }
            setRunUi(active = true)
            telemetryOption.isEnabled = false
            updateActionTextContrast(false)
            target.startSequence()
            startElapsedTimer()
        }
    }
    private val exit = TextView(context).apply {
        text = "Exit test"
        textSize = 14f
        setTextColor(Color.WHITE)
        gravity = android.view.Gravity.CENTER
        setPadding(dp(28), dp(20), dp(28), dp(20))
        background = actionButton(Color.RED, dp(14f))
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
    private val telemetryOption = CheckBox(context).apply {
        text = "Save telemetry in ZIP"
        textSize = 13f
        setTextColor(Color.WHITE)
        isChecked = false
        setOnCheckedChangeListener { _, checked -> saveTelemetry = checked }
        setPadding(dp(10), dp(6), dp(10), dp(6))
        background = outlinedButton(dp(10f))
        setShadowLayer(dp(2).toFloat(), 0f, 0f, Color.BLACK)
    }
    private val elapsedTime = TextView(context).apply {
        contentDescription = "Latency test elapsed time"
        text = "00:000"
        textSize = 30f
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
        addView(telemetryOption, LayoutParams(-2, -2, android.view.Gravity.BOTTOM or android.view.Gravity.END)
            .apply { rightMargin = dp(16); bottomMargin = controlsMinimumHeight() + dp(26) + dp(48) })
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
        exit.background = actionButton(Color.RED, dp(14f))
        updateActionTextContrast(targetWhite)
        telemetryOption.isEnabled = !active
        telemetryOption.visibility = if (active) GONE else VISIBLE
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

    /** Existing telemetry control outline. */
    private fun outlinedButton(radiusPx: Float): Drawable {
        fun outline(color: Int, strokePx: Int) = GradientDrawable().apply {
            shape = GradientDrawable.RECTANGLE
            cornerRadius = radiusPx
            setColor(Color.TRANSPARENT)
            setStroke(strokePx, color)
        }
        val outer = outline(Color.BLACK, dp(3))
        val inner = InsetDrawable(outline(Color.WHITE, dp(1)), dp(2))
        return LayerDrawable(arrayOf(outer, inner))
    }

    private fun controlsMinimumHeight(): Int = dp(54)

    private fun cancelCurrentRun() {
        stopElapsedTimer()
        target.stopSequence()
        onAbortMeasurement()
        resultDisplayed = true
        synchronized(latencyTelemetry) {
            latencyTelemetry.clear()
            latencyTelemetryBytes = 0
        }
        showRunResult("Test cancelled. No latency result was exported.")
        telemetryOption.isEnabled = true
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
        telemetryOption.isEnabled = true
    }

    private fun completeRun(usedPresentFence: Boolean) {
        stopElapsedTimer()
        resultDisplayed = true
        lastResultUsedPresentFence = usedPresentFence
        val result = try { JSONObject(onFinishMeasurement()) } catch (_: Exception) { JSONObject() }
        val first = result.optJSONObject("firstChangedRow")
        val full = result.optJSONObject("fullFrame")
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
            return String.format(
                java.util.Locale.US,
                "$label: %.1f ms median, %s, n=%d accepted runs; %s",
                value.optDouble("medianMs"), dispersion, acceptedRuns, quality,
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
        captureSummary = buildString {
            append(if (accepted) "Run accepted ($completed completed).\n" else "Run rejected. " + failureReasons.joinToString("; ") + ".\n")
            append(metric("First changed row (line-quantized)", first, firstObserved)).append('\n')
            append(metric("Full-frame change", full, fullObserved)).append('\n')
            append("\nSAMPLE COUNTS\n")
            append("First-change observations: $firstObserved\n")
            append("Full-frame observations: $fullObserved\n")
            append("Rejected video rows: ${stats?.optLong("rejectedObservations") ?: 0L}\n")
            append("Display transitions: ${stats?.optInt("transitionsRecorded") ?: 0} accepted, ${stats?.optInt("transitionsRejected") ?: 0} rejected\n")
            append("Source/decoder interruptions: ${stats?.optInt("invalidatedRuns") ?: 0}\n")
            append("\n95% spread is a robust estimate (2.96 × MAD), not an empirical percentile.\n")
            val timestampSource = if (lastResultUsedPresentFence == true)
                "SurfaceFlinger present-fence"
            else "HWUI frame-commit proxy"
            append("Timestamp: $timestampSource. Optical loopback estimate; not a direct panel-to-camera measurement.")
        }
        status.post { if (isAttachedToWindow) showRunResult(captureSummary) }
        start.text = "Start"
        start.background = actionButton(Color.GREEN, dp(18f))
        updateActionTextContrast(targetWhite)
        start.isEnabled = true
        start.alpha = 1f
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
                }
                val flags = row.optInt("flags")
                rowsSeen++
                if ((flags and 0x04) != 0 && (flags and 0x08) == 0) synchronizedRows++
                if ((flags and 0x10) != 0) validPixelRows++
                if ((flags and 0x60) == 0x60) timestampedRows++
            }
        }
        val presentations = root.optJSONArray("presentations")
        if (presentations != null) {
            frameCommits += presentations.length()
            for (i in 0 until presentations.length()) {
                if (presentations.optJSONObject(i)?.optBoolean("presentFence") == true) presentFenceCommits++
                else commitProxyCommits++
            }
        }
        presentationDrops = root.optLong("presentationDrops")
        val dropped = root.optLong("dropped")
        captureSummary = "Decoder raster telemetry (all lines, 32 horizontal bins): $rowsSeen rows; " +
            "$synchronizedRows sync-locked; $validPixelRows with valid pixels; " +
            "$timestampedRows with both decoder timestamps; $dropped decoder drops. " +
            "$frameCommits target frame commits ($presentFenceCommits present fences, $commitProxyCommits commit proxies); $presentationDrops commit-queue drops. " +
            "Timestamp source is kept consistent within each run; start a bounded run to calculate an optical-loopback estimate."
        val summary = "$instructions\n\n$captureSummary"
        status.post { if (isAttachedToWindow && !resultDisplayed && !target.isRunning) status.text = summary }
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
        private val onFrameCommit: (Boolean, Long, Long, Boolean) -> Unit,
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
                // Change state on a display-vsync callback, then timestamp the HW-renderer frame commit.
                val callbackRunGeneration = activeGeneration
                Choreographer.getInstance().postFrameCallback { frameTimeNs ->
                    if (!running || !isAttachedToWindow || !callbackGeneration.isCurrent(callbackRunGeneration)) return@postFrameCallback
                    // Match OpticalTransitionSequence::next(): one xorshift draw for the
                    // dwell, then a second draw for the next state. Keep unsigned modulo
                    // semantics identical to the native uint32_t implementation.
                    val holdRandom = nextRandom()
                    val baseHoldMs = 125L + ((holdRandom.toLong() and 0xffffffffL) % 73L)
                    val holdMs = baseHoldMs
                    val nextWhite = (nextRandom() and 1) != 0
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
                        onFrameCommit(committedState, frameTimeNs, presentationTimeNs, presentFence)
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