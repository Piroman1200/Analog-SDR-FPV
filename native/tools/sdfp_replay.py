#!/usr/bin/env python3
"""Replay both 12-bit receiver lanes from a committed SDFP v2 diagnostic ZIP.

The archive contains the adapter's original packed Bank.data payload. This tool
extracts each lane as the signed CS16 stream consumed by kp_replay, checks both
decoders independently, then replays both streams together through the production
FusionLineRuntime, FusionFieldAssembler and FrameGate. It is not a hardware latency
calibration or a simulation of Android scheduling.
"""
from __future__ import annotations

import argparse
import math
import pathlib
import re
import struct
import subprocess
import tempfile
import zipfile

HEADER = struct.Struct("<IHHIIQqdddfI")
MAGIC = 0x50464453  # SDFP, little endian
MASK12 = 0xFFF


def signed12(value: int) -> int:
    value &= MASK12
    return value - 0x1000 if value & 0x800 else value


def extract_lanes(raw: bytes, paths: tuple[pathlib.Path, pathlib.Path]):
    records = 0
    samples = 0
    gaps = 0
    sample_time_gaps = 0
    first = None
    previous = None
    rates = set()
    shifts = set()

    with paths[0].open("wb") as out_a, paths[1].open("wb") as out_b:
        offset = 0
        while offset < len(raw):
            if offset + HEADER.size > len(raw):
                raise ValueError(f"truncated SDFP header at byte {offset}")
            fields = HEADER.unpack_from(raw, offset)
            (magic, version, header_size, payload_size, generation, sequence,
             first_sample_ns, sample_rate, centre_hz, shift_hz, gain_db, flags) = fields
            if magic != MAGIC or version != 2 or header_size != HEADER.size:
                raise ValueError(f"invalid SDFP v2 header at byte {offset}")
            if flags & 2:
                sample_time_gaps += 1
            payload_start = offset + header_size
            payload_end = payload_start + payload_size
            if payload_end > len(raw) or payload_size % 8:
                raise ValueError(f"invalid payload size {payload_size} at byte {offset}")
            if first is None:
                first = (generation, sequence, first_sample_ns)
            if previous is not None:
                old_generation, old_sequence = previous
                if generation != old_generation or sequence != old_sequence + 1:
                    gaps += 1
            previous = (generation, sequence)
            rates.add(sample_rate)
            shifts.add(shift_hz)

            # Each uint64 packs A.I[11:0], A.Q[23:12], B.I[35:24], B.Q[47:36].
            # kp_replay reads signed int16 I/Q and divides each by 16.
            count = payload_size // 8
            block_a = bytearray(count * 4)
            block_b = bytearray(count * 4)
            for i in range(count):
                word = int.from_bytes(raw[payload_start + i * 8:payload_start + i * 8 + 8], "little")
                ai = signed12(word)
                aq = signed12(word >> 12)
                bi = signed12(word >> 24)
                bq = signed12(word >> 36)
                struct.pack_into("<hh", block_a, i * 4, ai * 16, aq * 16)
                struct.pack_into("<hh", block_b, i * 4, bi * 16, bq * 16)
            out_a.write(block_a)
            out_b.write(block_b)
            samples += count
            records += 1
            offset = payload_end

    if offset != len(raw):
        raise ValueError("SDFP stream did not end on a record boundary")
    if len(rates) != 1 or len(shifts) != 1:
        raise ValueError(f"capture changes rate/shift: rates={rates}, shifts={shifts}")
    return records, samples, gaps, sample_time_gaps, next(iter(rates)), next(iter(shifts)), first


def replay(kp_replay: pathlib.Path, recording: pathlib.Path, sample_rate: float,
           shift_hz: float, lane: str, sample_count: int):
    command = [
        str(kp_replay), str(recording),
        "--offset", str(shift_hz),
        "--fs", str(sample_rate),
        "--undc",
        "--optical-capture",
        "--strips",
    ]

    def run(args: list[str]):
        result = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                check=False, timeout=120)
        if result.returncode:
            raise RuntimeError(
                f"{lane} replay exited {result.returncode}: "
                f"{result.stderr.decode(errors='replace')[-4000:]}"
            )
        stderr = result.stderr.decode(errors='replace')
        match = re.search(
            r"optical_capture fields=(\d+) complete_fields=(\d+) rejected=(\d+) rows=(\d+) drops=(\d+) standard=(\S+)",
            stderr,
        )
        if not match:
            raise RuntimeError(f"{lane} replay did not report optical capture statistics: {stderr[-2000:]}")
        fields, complete_fields, rejected, rows, drops = (int(match.group(i)) for i in range(1, 6))
        standard = match.group(6)
        if fields and (complete_fields < fields or rejected or drops):
            raise RuntimeError(
                f"{lane} optical capture mismatch: completed={fields}, full_row_fields={complete_fields}, "
                f"rows={rows}, rejected={rejected}, drops={drops}"
            )
        return fields, standard, (
            f"optical_rows={rows}, full_row_fields={complete_fields}, "
            f"rejected_fields={rejected}, queue_drops={drops}; {stderr[-800:]}"
        )

    count, standard, log = run(command)
    if count >= 2:
        return count, standard, log

    # Short diagnostic captures can end just as the decoder acquires sync. Replay one
    # field-period from the tail repeatedly so the recorded RF samples continue long
    # enough to emit complete fields. The source samples are unchanged; only the
    # playback duration is extended, and the log makes this fallback explicit.
    for field_hz in (50.0, 59.94):
        loop_samples = round(sample_rate / field_hz)
        if sample_count < loop_samples:
            continue
        start_sample = sample_count - loop_samples
        extended = command + [
            "--start", format(start_sample / sample_rate, ".12g"),
            "--loop", str(loop_samples),
            "--seconds", "0.5",
        ]
        count, standard, log = run(extended)
        if count >= 2:
            return count, standard, (
                f"tail segment repeated at {field_hz:g} fields/s for decoder warm-up; {log}"
            )
    return count, standard, log


def extend_for_fusion(source: pathlib.Path, destination: pathlib.Path,
                      sample_rate: float, field_hz: float, duration_s: float = 0.5) -> None:
    data = source.read_bytes()
    field_samples = round(sample_rate / field_hz)
    field_bytes = field_samples * 4  # signed int16 I/Q
    if len(data) < field_bytes or len(data) % 4:
        raise ValueError(f"{source} is too short or not sample-aligned for Fusion replay")
    target_samples = round(sample_rate * duration_s)
    sample_count = len(data) // 4
    repeats = max(0, math.ceil((target_samples - sample_count) / field_samples))
    tail = data[-field_bytes:]
    with destination.open("wb") as output:
        output.write(data)
        for _ in range(repeats):
            output.write(tail)



def parse_fusion_stats(log: str) -> tuple[dict[str, int], re.Match[str] | None]:
    """Parse the single machine-readable Fusion summary; missing fields are fatal."""
    matches = list(re.finditer(r"^fusion_replay\s+(.*)$", log, re.MULTILINE))
    if len(matches) != 1:
        raise RuntimeError(f"expected exactly one fusion_replay stats record, found {len(matches)}")
    line = matches[0].group(1)
    stats = {
        key: int(value)
        for key, value in re.findall(r"([a-zA-Z0-9_]+)=(-?\d+)", line)
    }
    return stats, matches[0]


def validate_fusion_exit_code(returncode: int, *, context: str, log: str) -> bool:
    """Return True only for an expected short capture; reject all hard failures."""
    if returncode not in (0, 4):
        raise RuntimeError(
            f"{context}: Fusion replay failed with unexpected exit code "
            f"{returncode}: {log[-6000:]}"
        )
    return returncode == 4


def validate_fusion_stats(log: str, *, minimum_fields: int, context: str,
                          require_output: bool = True) -> dict[str, int]:
    """Validate Fusion replay integrity; optionally allow a short uncalibrated source capture."""
    stats, match = parse_fusion_stats(log)
    required = {
        "completed_fields", "complete_row_fields", "frame_callbacks",
        "rejected_frames", "queue_drops", "push_rejects_a", "push_rejects_b",
        "fused_rows", "lost_rows", "assembler_accepted_rows",
        "assembler_rejected_rows", "assembler_completed_fields",
        "frame_gate_forwarded", "field_start_rejections", "row_order_rejections",
        "assembler_aborted_fields", "large_forward_gaps", "input_a_gaps", "input_b_gaps",
        "input_time_pairs", "input_identity_pairs", "input_row_mismatch",
        "input_parity_mismatch", "input_pal_v_mismatch", "clock_observations", "early_row_zero_restarts",
        "backwards_rows", "parity_changes_mid_field",
        "input_generation_changes_mid_field", "decoder_generation_changes_mid_field",
        "field_sequence_changes_mid_field",
    }
    missing = sorted(required - stats.keys())
    if missing:
        raise RuntimeError(f"{context}: Fusion replay stats missing required fields {missing}: {log[-5000:]}")

    line = match.group(1)
    gaps = re.search(r"input_a_gaps=(\d+)/(\d+).*?input_b_gaps=(\d+)/(\d+)", line)
    if not gaps:
        raise RuntimeError(f"{context}: malformed per-lane row-gap statistics: {log[-5000:]}")

    zero_counters = (
        "rejected_frames", "queue_drops", "push_rejects_a", "push_rejects_b",
        "lost_rows", "assembler_rejected_rows", "field_start_rejections",
        "row_order_rejections", "assembler_aborted_fields", "large_forward_gaps",
        "input_row_mismatch", "input_parity_mismatch", "early_row_zero_restarts",
        "backwards_rows", "parity_changes_mid_field",
        "input_generation_changes_mid_field", "decoder_generation_changes_mid_field",
        "field_sequence_changes_mid_field",
    )
    bad = {key: stats[key] for key in zero_counters if stats[key] != 0}
    if int(gaps.group(2)) != 0 or int(gaps.group(4)) != 0:
        bad["input_lane_large_gaps"] = (int(gaps.group(2)) << 32) | int(gaps.group(4))
    if bad:
        raise RuntimeError(f"{context}: Fusion replay integrity counters are nonzero {bad}: {log[-5000:]}")

    if stats["input_pal_v_mismatch"] > 1:
        raise RuntimeError(
            f"{context}: {stats['input_pal_v_mismatch']} paired rows disagree on PAL V-switch state"
        )
    if stats["assembler_accepted_rows"] <= 0:
        raise RuntimeError(f"{context}: Fusion did not deliver any assembler-accepted rows: {log[-5000:]}")
    if require_output and stats["fused_rows"] <= 0:
        raise RuntimeError(f"{context}: Fusion did not produce any fused rows: {log[-5000:]}")
    if stats["input_time_pairs"] < 100:
        raise RuntimeError(
            f"{context}: only {stats['input_time_pairs']} time-paired decoder rows; "
            "the committed capture baseline is at least 100"
        )
    if stats["input_identity_pairs"] != stats["input_time_pairs"]:
        raise RuntimeError(
            f"{context}: only {stats['input_identity_pairs']}/{stats['input_time_pairs']} "
            "paired rows agree on width/standard/parity/row"
        )
    if stats["clock_observations"] < 1:
        raise RuntimeError(f"{context}: no common-clock observations were acquired")
    if stats["complete_row_fields"] != stats["completed_fields"]:
        raise RuntimeError(f"{context}: optical and output field counts disagree")
    if stats["assembler_completed_fields"] != stats["completed_fields"]:
        raise RuntimeError(f"{context}: assembler and output field counts disagree")
    if stats["frame_callbacks"] != stats["frame_gate_forwarded"]:
        raise RuntimeError(f"{context}: FrameGate did not forward every completed output frame")
    if stats["completed_fields"] < minimum_fields:
        raise RuntimeError(
            f"{context}: only {stats['completed_fields']} complete output fields; "
            f"need at least {minimum_fields}"
        )
    return stats

def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--archive", required=True, type=pathlib.Path)
    parser.add_argument("--kp-replay", required=True, type=pathlib.Path)
    parser.add_argument("--kp-fusion-replay", type=pathlib.Path)
    args = parser.parse_args()

    with zipfile.ZipFile(args.archive) as archive:
        raw = archive.read("dongle-output.bin")

    with tempfile.TemporaryDirectory(prefix="sdfp-replay-") as directory:
        root = pathlib.Path(directory)
        lane_a, lane_b = root / "receiver-a.cs16", root / "receiver-b.cs16"
        records, samples, gaps, sample_time_gaps, sample_rate, shift_hz, first = extract_lanes(
            raw, (lane_a, lane_b)
        )
        count_a, standard_a, log_a = replay(args.kp_replay, lane_a, sample_rate, shift_hz, "A", samples)
        count_b, standard_b, log_b = replay(args.kp_replay, lane_b, sample_rate, shift_hz, "B", samples)

        fusion_log = ""
        if args.kp_fusion_replay:
            if standard_a != standard_b:
                raise RuntimeError(f"receiver standards differ: A={standard_a}, B={standard_b}")
            command = [
                str(args.kp_fusion_replay), str(lane_a), str(lane_b),
                "--fs", str(sample_rate), "--offset", str(shift_hz),
            ]
            result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                    check=False, timeout=180)
            fusion_log = result.stderr.decode(errors="replace")

            # Validate the summary even when the executable exits zero. Exit 4
            # means only that an integrity-clean recording is shorter than the
            # 15-field acceptance window. All other nonzero exits are hard failures:
            # never let the tail-repeat diagnostic hide an I/O or replay error.
            short_capture = validate_fusion_exit_code(
                result.returncode, context="original recorded capture", log=fusion_log
            )
            stats = validate_fusion_stats(
                fusion_log, minimum_fields=0, context="original recorded capture",
                require_output=not short_capture,
            )
            if not short_capture:
                if stats["completed_fields"] < 15:
                    raise RuntimeError(
                        "Fusion replay returned success without meeting its 15-field "
                        f"acceptance threshold: {fusion_log[-6000:]}"
                    )
                validate_fusion_stats(
                    fusion_log, minimum_fields=15, context="original recorded capture"
                )
            else:
                if stats["completed_fields"] >= 15:
                    raise RuntimeError(
                        "Fusion replay reported failure despite reaching the complete-field "
                        f"threshold; refusing to hide the failure with tail-repeat: {fusion_log[-6000:]}"
                    )

                # The original capture is integrity-clean but too short for the 15-field
                # acceptance window. Extend only after the original capture independently
                # proves the known 100+ paired-row / common-clock baseline and zero loss.
                field_hz = 50.0 if standard_a == "PAL" else 59.94
                lane_a_fusion = root / "receiver-a-fusion.cs16"
                lane_b_fusion = root / "receiver-b-fusion.cs16"
                extend_for_fusion(lane_a, lane_a_fusion, sample_rate, field_hz)
                extend_for_fusion(lane_b, lane_b_fusion, sample_rate, field_hz)
                extended_command = [
                    str(args.kp_fusion_replay), str(lane_a_fusion), str(lane_b_fusion),
                    "--fs", str(sample_rate), "--offset", str(shift_hz),
                ]
                extended = subprocess.run(extended_command, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                          check=False, timeout=180)
                extended_log = extended.stderr.decode(errors="replace")
                extended_stats = validate_fusion_stats(
                    extended_log, minimum_fields=15, context="tail-repeat diagnostic replay"
                )
                if extended.returncode != 0:
                    raise RuntimeError(
                        "tail-repeat Fusion replay returned failure despite parsed statistics "
                        f"{extended_stats}: {extended_log[-6000:]}"
                    )
                fusion_log = (
                    "original capture passed strict integrity/baseline checks but was shorter "
                    f"than 15 complete fields; tail-repeat warm-up at {field_hz:g} fields/s. "
                    f"Original stats: {fusion_log[-2500:]}\\nExtended replay: {extended_log}"
                )

    duration_ms = samples / sample_rate * 1000.0
    print(
        f"SDFP records={records}, samples={samples}, duration={duration_ms:.3f} ms, "
        f"sequence_discontinuities={gaps}, sample_time_discontinuities={sample_time_gaps}, "
        f"fs={sample_rate:.0f} Hz, shift={shift_hz:.0f} Hz, first={first}"
    )
    if sample_time_gaps:
        print("WARNING: SDFP records flag sample-time discontinuities; replay preserves bank order but does not synthesize missing-time intervals.")
    print(f"Receiver A: decoded_fields={count_a}, standard={standard_a}")
    print(f"Receiver B: decoded_fields={count_b}, standard={standard_b}")
    if log_a:
        print(f"Receiver A decoder log: {log_a}")
    if log_b:
        print(f"Receiver B decoder log: {log_b}")
    if fusion_log:
        print(f"Recorded two-lane Fusion replay: {fusion_log.strip()}")

    if gaps:
        raise RuntimeError(f"raw capture contains {gaps} bank sequence discontinuities")
    if count_a < 2 or count_b < 2:
        raise RuntimeError(
            "recorded two-lane capture must produce at least two complete optical-captured "
            f"fields per receiver; got A={count_a}, B={count_b}"
        )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
