package com.fpvdroid.app

import android.content.Context
import android.view.Choreographer
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.PorterDuff
import android.graphics.PorterDuffXfermode
import android.graphics.RectF
import android.os.Handler
import android.os.Looper
import org.json.JSONObject
import android.view.View
import android.widget.FrameLayout
import android.widget.TextView
import kotlin.math.min

/**
 * Opt-in optical target preview. The transparent lower-right aperture reveals the native live-video inset.
 *
 * Captures Android hardware-renderer frame commits for each target transition. A commit is not proof of panel
 * scanout; it is the closest timestamp exposed by this View API and is labelled accordingly.
 */
internal class OpticalLatencyOverlay(
    context: Context,
    private val onStop: () -> Unit,
    private val onFrameCommit: (white: Boolean, frameTimeNs: Long, commitTimeNs: Long) -> Unit,
) : FrameLayout(context) {
    private val target = TargetView(context, onFrameCommit)
    private val instructions = "OPTICAL LOOPBACK\nAim the FPV camera at the screen so the flashing area fills as much of the picture as possible. Avoid reflections and hold still. The ROI is selected and aligned automatically."
    private var captureSummary = "Decoder telemetry: waiting for decoded raster rows."
    private val status = TextView(context).apply {
        text = "$instructions\n\n$captureSummary"
        setTextColor(Color.WHITE)
        textSize = 14f
        setPadding(dp(16), dp(12), dp(16), dp(12))
        setBackgroundColor(0xCC101418.toInt())
    }
    private val start = TextView(context).apply {
        text = "Run target preview"
        textSize = 15f
        setTextColor(Color.BLACK)
        gravity = android.view.Gravity.CENTER
        setPadding(dp(18), dp(12), dp(18), dp(12))
        setBackgroundColor(Color.WHITE)
        isClickable = true
        isFocusable = true
        setOnClickListener {
            target.startSequence()
            text = "Target sequence running"
            isEnabled = false
            alpha = 0.65f
        }
    }
    private val stop = TextView(context).apply {
        text = "Stop"
        textSize = 15f
        setTextColor(Color.WHITE)
        gravity = android.view.Gravity.CENTER
        setPadding(dp(22), dp(12), dp(22), dp(12))
        setBackgroundColor(0xCC9B2525.toInt())
        isClickable = true
        isFocusable = true
        setOnClickListener { onStop() }
    }

    init {
        isClickable = true
        addView(target, LayoutParams(-1, -1))
        addView(status, LayoutParams(-1, -2, android.view.Gravity.TOP))
        addView(start, LayoutParams(-2, -2, android.view.Gravity.BOTTOM or android.view.Gravity.START)
            .apply { leftMargin = dp(16); bottomMargin = dp(18) })
        addView(stop, LayoutParams(-2, -2, android.view.Gravity.BOTTOM or android.view.Gravity.END)
            .apply { rightMargin = dp(16); bottomMargin = dp(18) })
    }

    /**
     * Show the native measurement's fixed-size status ([Native.opticalPump]). Returns the number of decoder lines the
     * native side consumed in this call, so the poller can tell whether the queue was drained. A latency value is shown
     * only when the native session holds completed runs; its timestamps are HWUI frame commits, never panel scanout.
     */
    fun updateMeasurement(json: String): Int {
        val root = JSONObject(json)
        if (!root.optBoolean("active", false)) return 0
        val rows = root.optInt("rows")
        val state = root.optString("state")
        val roi = root.optJSONObject("roi")
        val roiText = if (roi != null && roi.optBoolean("valid")) {
            "ROI rows ${roi.optInt("rowBegin")}-${roi.optInt("rowEnd")}, bins ${roi.optInt("binBegin")}-${roi.optInt("binEnd")}, " +
                "${roi.optInt("minRows")} rows/field required (median ${roi.optInt("medianRows")})"
        } else "ROI: not selected yet"
        val stage = when (state) {
            "calibrating" -> "Calibrating: aligning the ROI to the target. Press \"Run target preview\" and keep the camera still."
            "verifying" -> "Verifying: measuring decoded rows per field inside the ROI."
            "measuring" -> "Measuring: ${root.optInt("completedRuns")} of 20 runs complete (${root.optInt("attemptedRuns")} started)."
            "done" -> "Done: ${root.optInt("completedRuns")} runs."
            "failed" -> when (root.optString("failure")) {
                "no_roi" -> "Failed: no region of the decoded picture followed the target. Check aim, exposure and reflections, then stop and retry."
                "low_coverage" -> "Failed: too few decoded rows per field inside the ROI. Check the signal, then stop and retry."
                else -> "Failed: measurement session could not start."
            }
            else -> state
        }
        captureSummary = "$stage\n$roiText\n" +
            "Decoder lines: ${root.optLong("lines")} (${root.optLong("syncLines")} sync-locked, ${root.optLong("pixelLines")} valid pixels, " +
            "${root.optLong("timestampedLines")} timestamped), ${root.optLong("decoderDrops")} decoder drops. " +
            "Target frame commits: ${root.optLong("commits")} (${root.optLong("rejectedCommits")} rejected, ${root.optLong("commitDrops")} queue drops). " +
            "Source changes restarting calibration: ${root.optInt("generationRestarts")}; runs discarded: ${root.optInt("discardedRuns")}.\n" +
            metricLine("First-pixel", root.optJSONObject("firstPixel")) + "\n" + metricLine("Full-ROI", root.optJSONObject("fullFrame")) +
            "\nPresentation time = HWUI frame commit (a proxy, not panel scanout); results are not a bench measurement until validated."
        status.text = "$instructions\n\n$captureSummary"
        return rows
    }

    private fun metricLine(name: String, m: org.json.JSONObject?): String {
        if (m == null || !m.optBoolean("valid")) return "$name latency: no valid run yet"
        return "$name latency: median %.1f ms, MAD %.1f ms over %d runs".format(
            m.optDouble("medianMs"), m.optDouble("madMs"), m.optInt("count"))
    }

    fun updateCaptureError() {
        captureSummary = "Decoder telemetry unavailable; no latency result is produced."
        status.text = "$instructions\n\n$captureSummary"
    }

    fun stopSequence() = target.stopSequence()

    private fun dp(value: Int) = (value * resources.displayMetrics.density + 0.5f).toInt()

    private class TargetView(context: Context, private val onFrameCommit: (Boolean, Long, Long) -> Unit) : View(context) {
        private val handler = Handler(Looper.getMainLooper())
        private val paint = Paint(Paint.ANTI_ALIAS_FLAG)
        private val clear = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            xfermode = PorterDuffXfermode(PorterDuff.Mode.CLEAR)
        }
        private val inset = RectF()
        private var white = true
        private var running = false
        private var rng = 0x6D2B79F5
        private val transition = object : Runnable {
            override fun run() {
                if (!running || !isAttachedToWindow || !isHardwareAccelerated) return
                // Change state on a display-vsync callback, then timestamp the HW-renderer frame commit.
                Choreographer.getInstance().postFrameCallback { frameTimeNs ->
                    if (!running || !isAttachedToWindow) return@postFrameCallback
                    rng = rng xor (rng shl 13)
                    rng = rng xor (rng ushr 17)
                    rng = rng xor (rng shl 5)
                    val nextWhite = (rng and 1) != 0
                    if (nextWhite == white) {
                        scheduleNext() // same-state PRBS dwell: no display transition to timestamp
                        return@postFrameCallback
                    }
                    white = nextWhite
                    val committedState = white
                    // minSdk is 29: registerFrameCommitCallback is available on every supported device.
                    viewTreeObserver.registerFrameCommitCallback {
                        if (!running || !isAttachedToWindow) return@registerFrameCommitCallback
                        // Timestamp immediately at the HWUI commit callback, before any UI/JNI work can add delay.
                        onFrameCommit(committedState, frameTimeNs, System.nanoTime())
                        scheduleNext()
                    }
                    postInvalidateOnAnimation()
                }
            }
        }

        private fun scheduleNext() {
            if (!running) return
            val holdMs = 300L + (((rng ushr 1) and 0x7f).toLong() % 151L)
            handler.postDelayed(transition, holdMs)
        }

        fun startSequence() {
            if (running) return
            running = true
            handler.removeCallbacks(transition)
            handler.postDelayed(transition, 350L)
        }

        fun stopSequence() {
            running = false
            handler.removeCallbacks(transition)
            white = true
            invalidate()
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
            inset.set(w - margin - iw, h - margin - ih, w - margin, h - margin)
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
                height - dp(86).toFloat(), paint)
        }

        private fun dp(value: Int) = (value * resources.displayMetrics.density + 0.5f).toInt()
    }
}
