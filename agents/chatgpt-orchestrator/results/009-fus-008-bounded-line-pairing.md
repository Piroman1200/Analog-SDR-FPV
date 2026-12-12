# FUS-008 — bounded completed-line pairing and runtime core

## Implemented

- Two independent SPSC queues accept decoder `CompletedLine` callbacks and copy borrowed RGBX rows into fixed, preallocated storage. Queue capacity is fixed; overflow rejects the newest row without blocking the producer.
- Within each input/decoder generation, source and completion timestamps must be nondecreasing. Timestamp ordering is tracked even for valid rows rejected by a full queue.
- Generation changes are signalled through atomic epochs before payload validation or queue-capacity checks. The consumer flushes both queues when either producer restarts, including malformed first callbacks and overflowed restart rows.
- A pair remains borrowed in its queue slots until `consume_pair()`; generation changes invalidate in-flight pairs before their staged output is published.
- Pairing requires matching PAL/NTSC standard, field parity, picture-row identity, PAL V-switch state and row width. An explicit A-to-B monotonic clock calibration applies offset and drift; invalid, uncertain, stale, future or excessive-skew pairs are rejected.
- Bounded horizontal registration searches a limited shift range, rejects flat/ambiguous rows and search-boundary solutions, and computes RGBX luminance once per input pixel rather than once per candidate shift.
- Registered overlap is passed to the existing decoded-video quality estimator and stateful region selector using fixed caller-owned scratch.
- `FusionLineRuntime` owns both queues, stages output until pair ownership is successfully released, waits a bounded time for the other source, then emits the freshest eligible single-source row. Registration rejection also falls back to the freshest eligible member of the pair.
- Fallback rejects stale, future, malformed, unlocked and holdover-only rows; it checks generation epochs before reading queue heads and before releasing/publishing a staged row.
- Runtime diagnostics expose fused/fallback/no-output totals and pair, registration and stale-fallback rejections. No decoder PLL state is read or modified, and no cross-channel timing correction is fed back to either decoder.

## Tests

Native tests cover clock offset/drift, row identity, PAL V-switch and field parity, excessive skew, invalid calibration, stale rows, queue overflow, timestamp regression, generation changes (including malformed/overflowed restart callbacks), in-flight pair invalidation, bounded wait/fallback, registration rejection, freshest-source fallback, and holdover rejection. CI also exercises synthetic PAL/NTSC IQ replay.

## Integration boundary and limitations

This PR provides a native pairing/registration/quality/runtime primitive. It is not wired into the live Android capture/render path. The current Android Radio/USB path constructs one analog `FrontEnd` for one stream; it does not expose two independently tunable logical receiver channels from the existing RTL8812BU device. Do not feed the coordinator a duplicated stream and call it dual-receiver fusion.

Clock offset/drift is supplied as explicit calibration metadata. Live calibration/holdover estimation and source-path/group-delay calibration are not implemented. Queue capacity and the 3 ms pair wait are conservative software defaults, not hardware-measured limits. Synthetic replay does not establish two-stream hardware operation or production fusion quality.

No third-party source or algorithm is copied in this slice.
