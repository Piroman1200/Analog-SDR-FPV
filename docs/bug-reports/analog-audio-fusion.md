## Bug report / implementation scope

**Observed behaviour**
- Analog audio startup is delayed after video reception begins.
- In Fusion mode audio can become static/noisy or switch unstably between A/B paths.
- The current set of audio tuning options appears unnecessarily complex for the intended user workflow.

**Expected behaviour**
- Audio starts promptly and predictably with the selected analog reception mode.
- Off, Best and Combine retain their expected audio behaviour.
- Fusion selects the usable A/B audio source using the same quality/availability policy as the video diversity path, avoiding rapid noisy switching and discontinuities.
- Expose only tuning controls that have a clear, user-observable purpose; keep implementation parameters internal where possible.

**Investigation starting points**
- `AudioPlayback.kt`: AudioTrack lifecycle, buffer sizing, focus and startup.
- Native audio demodulation / radio source-selection path.
- `docs/design/analog-audio-reception.md`.

**Acceptance criteria**
1. Measure and reduce time from valid analog audio availability to audible output.
2. Add deterministic tests for A/B availability, quality changes and source switching.
3. Prevent repeated source flapping and handle source loss/recovery cleanly.
4. Verify Off/Best/Combine behaviour is unchanged.
5. Document which user-facing audio controls remain and why.

**Status**
Draft tracking PR only. No implementation is included yet; this PR records the defect and acceptance criteria for a focused implementation.