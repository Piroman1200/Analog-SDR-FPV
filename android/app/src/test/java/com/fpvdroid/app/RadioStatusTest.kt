package com.fpvdroid.app

import org.junit.Assert.assertEquals
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class RadioStatusTest {
    @Test
    fun missingStaticNoiseIsConservativelyTreatedAsUnusable() {
        val status = RadioStatus.parse("""{"mode":"watch","video":{"locked":true,"std":"PAL"}}""")
        assertEquals(1.0f, status.video!!.staticNoise, 0.0f)
    }


    @Test
    fun nonFiniteStaticNoiseIsConservativelyTreatedAsUnusable() {
        val nan = RadioStatus.parse("""{"video":{"static_noise":"NaN"}}""")
        val positiveInfinity = RadioStatus.parse("""{"video":{"static_noise":"Infinity"}}""")
        assertEquals(1.0f, nan.video!!.staticNoise, 0.0f)
        assertEquals(1.0f, positiveInfinity.video!!.staticNoise, 0.0f)
    }

    @Test
    fun measuredStaticNoiseAndDecoderEvidenceAreParsed() {
        val low = RadioStatus.parse("""{"video":{"static_noise":0.23,"static_noise_lines":96,"lock":0.82,"fps":59.94,"burst_error_rad":0.22,"sync_snr_db":13.5,"decoded_frames":34}}""")
        val high = RadioStatus.parse("""{"video":{"static_noise":1.7,"static_noise_lines":12,"lock":1.2,"burst_error_rad":-0.4}}""")
        assertEquals(0.23f, low.video!!.staticNoise, 0.0001f)
        assertEquals(96L, low.video!!.staticNoiseLines)
        assertEquals(0.82f, low.video!!.lockFraction, 0.0001f)
        assertEquals(0.22f, low.video!!.burstErrorRad, 0.0001f)
        assertEquals(13.5f, low.video!!.syncSnrDb, 0.0001f)
        assertEquals(34L, low.video!!.decodedFrames)
        assertEquals(-0.4f, high.video!!.burstErrorRad, 0.0001f)
        assertEquals(1.0f, high.video!!.staticNoise, 0.0f)
        assertEquals(12L, high.video!!.staticNoiseLines)
        assertEquals(1.0f, high.video!!.lockFraction, 0.0f)
    }
}
