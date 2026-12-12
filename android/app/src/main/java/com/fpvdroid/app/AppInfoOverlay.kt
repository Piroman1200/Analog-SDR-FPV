package com.fpvdroid.app

import android.content.Context
import android.graphics.Color
import android.graphics.Typeface
import android.view.Gravity
import android.widget.TextView

/**
 * Lightweight Android-side information overlay. It sits above the native SurfaceView, is updated only by the
 * existing 4 Hz status poll, and never consumes touch input or enters the video/rendering pipeline.
 */
class AppInfoOverlay(context: Context) : TextView(context) {
    init {
        setTextColor(Color.WHITE)
        setTextSize(android.util.TypedValue.COMPLEX_UNIT_SP, 12f)
        typeface = Typeface.create("monospace", Typeface.NORMAL)
        includeFontPadding = false
        maxLines = 4
        gravity = Gravity.START or Gravity.CENTER_VERTICAL
        setPadding(dp(10f).toInt(), dp(8f).toInt(), dp(10f).toInt(), dp(8f).toInt())
        background = rounded(Color.argb(172, 8, 10, 14), dp(8f), Color.argb(90, 255, 255, 255), dp(1f).toInt())
        isClickable = false
        isFocusable = false
        importantForAccessibility = IMPORTANT_FOR_ACCESSIBILITY_NO
        visibility = GONE
    }

    fun showInfo(value: String?) {
        text = value.orEmpty()
        visibility = if (value.isNullOrBlank()) GONE else VISIBLE
    }
}
