#!/usr/bin/env python3
"""Boot the real game headlessly and fly every adventure level, then drive the
touch controls with scripted taps.

Usage:
    StartupSmokeTests.py GAME_EXE [--frames N] [--compare OTHER_GAME_EXE] [--touch]

Needs a display (CI wraps it in xvfb-run). Smoke tests use a fixed timestep
and a fixed random seed, so two builds render the same frames: --compare
checks that a second build (e.g. the OpenGL ES 3 one) draws each level like
the first. Build both with the same compiler and build type: the game's
simulation is deterministic for one binary, but different optimization levels
round floating-point math differently and the levels drift apart.
"""

from __future__ import annotations

import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

LEVELS = (1, 2, 3)


# Invalid --smoke-touch-tap values the game must refuse
INVALID_TAPS = ("1:fire:garbage", "1:0.5:0.5garbage", "1:stick:2147483647", "0:pause", "1:0.5",
                "1:pause:2:3", "1:1.5:0.5", "1: 0.5:0.5", "1:nan:0.5", "1:nowhere")


def launch(exe: Path, home: Path, args: list[str], timeout: int) -> tuple[int, str]:
    env = dict(os.environ)
    env["HOME"] = str(home)
    env["XDG_CONFIG_HOME"] = str(home / ".config")
    env["XDG_DATA_HOME"] = str(home / ".local/share")
    env.setdefault("SDL_AUDIO_DRIVER", "dummy")
    env.setdefault("ASAN_OPTIONS", "detect_leaks=0")		# GL drivers leak by design
    env.setdefault("UBSAN_OPTIONS", "print_stacktrace=1")
    command = [str(exe), *args]
    try:
        result = subprocess.run(command, env=env, cwd=exe.parent, capture_output=True, text=True, timeout=timeout)
    except subprocess.TimeoutExpired as error:
        raise SystemExit(f"FAIL (timed out after {timeout}s): {' '.join(command)}\n{error.stdout or ''}{error.stderr or ''}")
    output = result.stdout + result.stderr
    # UBSan reports and carries on by default: a report must still fail the test
    if "runtime error:" in output:
        raise SystemExit(f"FAIL (undefined behavior): {' '.join(command)}\n{output}")
    return result.returncode, output


def run_game(exe: Path, home: Path, args: list[str], timeout: int) -> str:
    returncode, output = launch(exe, home, args, timeout)
    if returncode != 0 or "Smoke test passed" not in output:
        raise SystemExit(f"FAIL (exit {returncode}): {' '.join(args)}\n{output}")
    return output


def load_bmp(path: Path) -> tuple[int, int, bytes]:
    """Minimal reader for the uncompressed 24/32-bit BMPs the game writes."""
    data = path.read_bytes()
    if data[:2] != b"BM":
        raise SystemExit(f"FAIL: {path} is not a BMP")
    offset = int.from_bytes(data[10:14], "little")
    width = int.from_bytes(data[18:22], "little", signed=True)
    height = int.from_bytes(data[22:26], "little", signed=True)
    bpp = int.from_bytes(data[28:30], "little")
    if bpp not in (24, 32):
        raise SystemExit(f"FAIL: {path} has unsupported depth {bpp}")
    stride = (width * (bpp // 8) + 3) & ~3
    rows = []
    for y in range(abs(height)):
        row = data[offset + y * stride: offset + y * stride + width * (bpp // 8)]
        rgb = bytearray()
        for x in range(width):
            px = row[x * (bpp // 8): x * (bpp // 8) + 3]
            rgb += px
        rows.append(bytes(rgb))
    if height > 0:
        rows.reverse()
    return width, abs(height), b"".join(rows)


def compare(a: Path, b: Path, label: str) -> None:
    wa, ha, pa = load_bmp(a)
    wb, hb, pb = load_bmp(b)
    if (wa, ha) != (wb, hb):
        raise SystemExit(f"FAIL: {label}: screenshot sizes differ ({wa}x{ha} vs {wb}x{hb})")
    total = 0
    far = 0
    for i in range(0, len(pa), 3):
        d = max(abs(pa[i] - pb[i]), abs(pa[i + 1] - pb[i + 1]), abs(pa[i + 2] - pb[i + 2]))
        total += d
        if d > 24:
            far += 1
    pixels = wa * ha
    mean = total / pixels
    far_fraction = far / pixels
    print(f"  {label}: mean difference {mean:.2f}, {far_fraction * 100:.2f}% of pixels differ by more than 24")
    if mean > 2.0 or far_fraction > 0.01:
        raise SystemExit(f"FAIL: {label}: the two builds render differently")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("exe", type=Path)
    parser.add_argument("--frames", type=int, default=300)
    parser.add_argument("--compare", type=Path)
    parser.add_argument("--touch", action="store_true", help="also drive the touch controls")
    args = parser.parse_args()

    exe = args.exe.resolve()
    other = args.compare.resolve() if args.compare else None

    with tempfile.TemporaryDirectory(prefix="n2-smoke-") as folder:
        scratch = Path(folder)
        home = scratch / "home"
        (home / ".config").mkdir(parents=True)
        (home / ".local/share").mkdir(parents=True)

        print(f"Boot flow ({exe.name})")
        run_game(exe, home, ["--smoke-test-frames", str(args.frames)], 300)

        for level in LEVELS:
            print(f"Level {level}")
            shot = scratch / f"level{level}.bmp"
            run_game(exe, home, ["--level", str(level), "--smoke-test-frames", str(args.frames),
                                 "--smoke-screenshot", str(shot)], 600)
            if other:
                other_shot = scratch / f"level{level}-other.bmp"
                run_game(other, home, ["--level", str(level), "--smoke-test-frames", str(args.frames),
                                       "--smoke-screenshot", str(other_shot)], 600)
                compare(shot, other_shot, f"level {level}")

        if args.touch:
            print("Invalid --smoke-touch-tap values")
            for value in INVALID_TAPS:
                returncode, output = launch(exe, home, ["--level", "1", "--smoke-test-frames", "5",
                                                        "--smoke-touch-tap", value], 60)
                if returncode == 0 or "Invalid --smoke-touch-tap" not in output:
                    raise SystemExit(f"FAIL: --smoke-touch-tap {value} was accepted\n{output}")

            # Fixed and floating flight overlays
            for layout in ("fixed", "floating"):
                print(f"Touch overlay ({layout} stick)")
                run_game(exe, home, ["--level", "1", "--smoke-test-frames", "120",
                                     "--smoke-touch-preview", layout], 300)

            # A first touch reveals the overlay, the next one on Pause pauses...
            pause = ["--smoke-touch-tap", "20:0.5:0.5", "--smoke-touch-tap", "60:pause"]
            print("Touch pause")
            output = run_game(exe, home, ["--level", "1", "--smoke-test-frames", "150", *pause], 300)
            if ", paused" not in output:
                raise SystemExit(f"FAIL: tapping Pause didn't pause the game\n{output}")

            # ...and Back (below the HUD in the pause menu) resumes
            print("Touch resume")
            output = run_game(exe, home, ["--level", "1", "--smoke-test-frames", "150", *pause,
                                          "--smoke-touch-tap", "100:back"], 300)
            if ", paused" in output:
                raise SystemExit(f"FAIL: tapping Back didn't resume the game\n{output}")

            # Holding the stick steers: the frame must differ from an untouched run.
            # The player only takes control once the ship has warped in (~2.5 s).
            print("Touch steering")
            still = scratch / "still.bmp"
            steered = scratch / "steered.bmp"
            run_game(exe, home, ["--level", "1", "--smoke-test-frames", "300", "--smoke-touch-preview", "fixed",
                                 "--smoke-screenshot", str(still)], 300)
            run_game(exe, home, ["--level", "1", "--smoke-test-frames", "300", "--smoke-touch-preview", "fixed",
                                 "--smoke-touch-tap", "150:stick:140", "--smoke-screenshot", str(steered)], 300)
            if still.read_bytes() == steered.read_bytes():
                raise SystemExit("FAIL: holding the touch stick didn't steer")

    print("All smoke tests passed.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
