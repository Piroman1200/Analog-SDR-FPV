package com.fpvdroid.app

import androidx.test.ext.junit.runners.AndroidJUnit4
import org.junit.Assert.assertEquals
import org.junit.Test
import org.junit.runner.RunWith

private object NativeLibusbProbe {
    init { System.loadLibrary("fpvdroid") }
    external fun probe(): Int
}

@RunWith(AndroidJUnit4::class)
class LibusbRuntimeSubstitutionTest {
    @Test(timeout = 15000)
    fun modifiedSharedLibraryLoadsAndInitializes() {
        // The workflow replaces libusb-1.0.so with a source-built, interface-compatible variant
        // carrying a test-only marker. The probe checks that marker before calling libusb_init_context() with Android's no-device-discovery option.
        assertEquals(0, NativeLibusbProbe.probe())
    }
}
