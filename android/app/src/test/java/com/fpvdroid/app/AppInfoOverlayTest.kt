package com.fpvdroid.app

import android.view.View
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class AppInfoOverlayTest {
    @Test
    fun settingIsOffByDefaultAndPersists() {
        val context = RuntimeEnvironment.getApplication()
        context.getSharedPreferences("settings", 0).edit().clear().commit()
        assertFalse(Settings(context).appInfoOverlay)
        Settings(context).appInfoOverlay = true
        assertTrue(Settings(context).appInfoOverlay)
    }

    @Test
    fun overlayIsHiddenUntilGivenInformationAndClearsCleanly() {
        val context = RuntimeEnvironment.getApplication()
        val overlay = AppInfoOverlay(context)
        assertEquals(View.GONE, overlay.visibility)
        overlay.showInfo("R8 · 5806.00 MHz\nSNR 18 dB · PAL · 50.0 fps\nVIDEO LOCKED")
        assertEquals(View.VISIBLE, overlay.visibility)
        assertTrue(overlay.text.toString().contains("5806.00 MHz"))
        overlay.showInfo(null)
        assertEquals(View.GONE, overlay.visibility)
        assertEquals("", overlay.text.toString())
    }

    @Test
    fun overlayDoesNotConsumeTouches() {
        val context = RuntimeEnvironment.getApplication()
        val overlay = AppInfoOverlay(context)
        assertFalse(overlay.isClickable)
        assertFalse(overlay.isFocusable)
    }
}
