#!/usr/bin/env python3
"""Deterministic PAL/NTSC IQ replay smoke gate; requires kp_gen and kp_replay."""
import argparse
import pathlib
import re
import subprocess
import tempfile


def run(command):
    result = subprocess.run(command, text=True, stdout=subprocess.PIPE,
                            stderr=subprocess.PIPE, timeout=180)
    if result.returncode:
        raise RuntimeError(
            f"command failed ({result.returncode}): {' '.join(map(str, command))}\n"
            f"stdout:\n{result.stdout}\nstderr:\n{result.stderr}")
    return result


def check_standard(gen, replay, work, standard, pal):
    stem = work / standard.lower()
    command = [str(gen), str(stem), "--frames", "8"]
    if pal:
        command.append("--pal")
    run(command)
    recording = pathlib.Path(str(stem) + ".cs16")
    sidecar = pathlib.Path(str(stem) + ".json")
    if not recording.is_file() or recording.stat().st_size == 0:
        raise RuntimeError(f"{standard}: generator did not create a non-empty IQ recording")
    if not sidecar.is_file() or f'"std": "{standard}"' not in sidecar.read_text():
        raise RuntimeError(f"{standard}: generated sidecar does not declare the expected standard")

    grid = work / f"{standard.lower()}-grid.txt"
    result = run([str(replay), str(recording), "--seconds", "0.25", "--grid", str(grid)])
    summary = result.stderr
    match = re.search(r"frames (\d+) \((\d+)x(\d+)\)", summary)
    if not match:
        raise RuntimeError(f"{standard}: replay summary did not contain frame dimensions:\n{summary}")
    frames, width, height = map(int, match.groups())
    expected_height = 576 if pal else 484
    if frames < 1 or (width, height) != (720, expected_height):
        raise RuntimeError(
            f"{standard}: expected at least one {720}x{expected_height} frame; "
            f"got {frames} frames at {width}x{height}")

    expected_line_us = 64.0 if pal else 1e6 / (4.5e6 / 286)
    locked_rows = []
    if grid.is_file():
        for line in grid.read_text().splitlines():
            fields = line.split()
            if len(fields) >= 9:
                try:
                    line_us, lock_recent = float(fields[3]), float(fields[8])
                except ValueError:
                    continue
                if lock_recent > 0.2 and abs(line_us - expected_line_us) < 0.5:
                    locked_rows.append(line)
    if not locked_rows:
        raise RuntimeError(
            f"{standard}: no replay grid sample showed recent lock near "
            f"{expected_line_us:.3f} us line period")
    print(f"{standard}: PASS — {frames} frame(s), {width}x{height}, "
          f"{len(locked_rows)} locked grid sample(s)")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--gen", required=True, type=pathlib.Path)
    parser.add_argument("--replay", required=True, type=pathlib.Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="fpvdroid-replay-") as directory:
        work = pathlib.Path(directory)
        check_standard(args.gen.resolve(), args.replay.resolve(), work, "NTSC", False)
        check_standard(args.gen.resolve(), args.replay.resolve(), work, "PAL", True)


if __name__ == "__main__":
    main()
