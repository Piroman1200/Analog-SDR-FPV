# FUS-008 independent IQ replay

The `fusion_iq_replay` native CTest generates a deterministic PAL and NTSC composite-video source, FM-modulates it into complex baseband IQ, and feeds two independent `FrontEnd` instances.

The two paths deliberately differ in:
- RF sample delay (including a fractional-sample offset);
- receiver-local timestamp epoch and linear drift;
- callback-arrival delay and deterministic callback jitter;
- independent additive IQ noise and slow amplitude fading;
- one deliberately dropped B completed-line callback.

The test then drains the bounded `FusionLineRuntime` and checks independent decoder lock, relative clock acquisition, fused output, and queue-capacity limits.

This is a software regression fixture, not a physical RTL8812BU measurement. The RTL8812BU exposes two same-frequency antenna observations from one USB device; it is not two independently tunable receivers. Real adapter path skew, sustained callback latency, and RF fade performance still require measurements on the target hardware.

The synthetic source uses grayscale video without a colour burst, so the replay explicitly disables the quality estimator's colour-validity requirement. Production defaults remain unchanged.
