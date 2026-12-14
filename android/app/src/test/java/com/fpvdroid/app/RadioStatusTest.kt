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

    @Test
    fun wholePipelineStageMetricsAreParsedAndMissingMetricsStayOptional() {
        val status = RadioStatus.parse("""{"dsp_load":0.42,"decode_load":0.31,"pipeline":{
            "bank_queue_depth":12,"bank_queue_capacity":512,"decode_queue_depth":4,"decode_queue_capacity":128,
            "usb_callback_copy":{"count":1000,"average_us":42.5,"p50_us":32.0,"p95_us":64.0,"p99_us":128.0,"maximum_us":180.0},
            "dsp_queue_wait":{"count":999,"average_us":210.0,"p50_us":128.0,"p95_us":512.0,"p99_us":1024.0,"maximum_us":1200.0},
            "dsp_bank_processing":{"count":999,"average_us":850.0,"p50_us":512.0,"p95_us":1024.0,"p99_us":2048.0,"maximum_us":2200.0},
            "decode_queue_wait":{"count":180,"average_us":1200.0,"p50_us":1024.0,"p95_us":2048.0,"p99_us":4096.0,"maximum_us":5000.0},
            "decoder_block_processing":{"count":180,"average_us":4200.0,"p50_us":4096.0,"p95_us":8192.0,"p99_us":8192.0,"maximum_us":9100.0}
        }}""")
        val pipeline = status.pipeline!!
        assertEquals(0.42, status.dspLoad, 0.0001)
        assertEquals(0.31, status.decodeLoad, 0.0001)
        assertEquals(12, pipeline.bankQueueDepth)
        assertEquals(512, pipeline.bankQueueCapacity)
        assertEquals(4, pipeline.decodeQueueDepth)
        assertEquals(128, pipeline.decodeQueueCapacity)
        assertEquals(1000L, pipeline.usbCallback!!.count)
        assertEquals(42.5, pipeline.usbCallback.averageUs, 0.001)
        assertEquals(64.0, pipeline.usbCallback.p95Us, 0.001)
        assertEquals(128.0, pipeline.usbCallback.p99Us, 0.001)
        assertEquals(1200.0, pipeline.dspQueueWait!!.maximumUs, 0.001)
        assertEquals(850.0, pipeline.dspBank!!.averageUs, 0.001)
        assertEquals(2048.0, pipeline.decodeQueueWait!!.p95Us, 0.001)
        assertEquals(9100.0, pipeline.decoderBlock!!.maximumUs, 0.001)

        val oldNative = RadioStatus.parse("""{"mode":"watch"}""")
        assertEquals(null, oldNative.pipeline)
    }

    @Test
    fun fusionDiagnosticsAreParsedAndSanitized() {
        val status = RadioStatus.parse("""{"fusion":{
            "active":true,"clock_state":"locked","queue_a":3,"queue_b":2,"overflow_a":4,"overflow_b":0,
            "fused_rows":1200,"fallback_a_rows":18,"fallback_b_rows":9,
            "pair_rejections":3,"skew_rejections":2,"mismatch_rejections":1,"invalid_clock_rejections":4,"holdover_rejections":6,
            "fallback_wait_expiries":8,"fallback_without_eligible_source":9,"registration_fallbacks":5,
            "pair_age_a_ms":1.2,"pair_age_b_ms":1.4,"clock_offset_us":3000,"registration_rejections":5,"stale_fallback_rejections":7,
            "pair_skew_us":42.5,"maximum_pair_skew_us":110.0,"clock_drift_ppm":145,
            "clock_uncertainty_valid":true,"clock_uncertainty_us":8.5,"clock_observations":90,
            "registration_valid":true,"registration_confidence":0.82
        }}""")
        val fusion = status.fusion!!
        assertEquals(true, fusion.active)
        assertEquals("locked", fusion.clockState)
        assertEquals(3, fusion.queueA)
        assertEquals(4L, fusion.overflowA)
        assertEquals(1200L, fusion.fusedRows)
        assertEquals(18L, fusion.fallbackARows)
        assertEquals(42.5, fusion.pairSkewUs, 0.001)
        assertEquals(2L, fusion.skewRejections)
        assertEquals(8L, fusion.fallbackWaitExpiries)
        assertEquals(3000.0, fusion.clockOffsetUs, 0.001)
        assertEquals(145.0, fusion.clockDriftPpm, 0.001)
        assertEquals(true, fusion.clockUncertaintyValid)
        assertEquals(0.82f, fusion.registrationConfidence, 0.001f)
    }

    @Test
    fun absentFusionDiagnosticsRemainOptional() {
        assertEquals(null, RadioStatus.parse("""{"mode":"watch"}""").fusion)
    }

    @Test
    fun unknownFusionClockStateFailsClosedToUnlocked() {
        val fusion = RadioStatus.parse("""{"fusion":{"active":true,"clock_state":"broken"}}""").fusion!!
        assertEquals("unlocked", fusion.clockState)
    }
}
