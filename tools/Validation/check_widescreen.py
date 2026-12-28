"""Verify a -MenuTest -WeatherTest -WidescreenTest run with the SA Widescreen Fix."""
import argparse
import math
from pathlib import Path
import re

from tools.Assets.disc import ROOT, check
from tools.Validation import check_camera, check_weather


DISPLAY = re.compile(r"^DISPLAY frame=(\d+) fix=(\d) size=(\d+)x(\d+) aspect=([\d.]+) fov=([\d.]+)$", re.M)


def verify_display(session):
    captures = {}
    for frame, loaded, width, height, aspect, fov in DISPLAY.findall(session):
        frame, width, height = int(frame), int(width), int(height)
        # The first splash can precede CDraw::CalculateAspectRatio.
        if frame == 620000:
            continue
        check(loaded == "1", f"Widescreen Fix missing at {frame}")
        check(height > 0 and width > 0, f"invalid back buffer at {frame}")
        ratio = width / height
        check(abs(ratio - 16 / 9) < .002, f"expected a 16:9 back buffer, got {width}x{height}")
        check(abs(float(aspect) - ratio) < .0001, f"engine aspect mismatch at {frame}")
        check(frame not in captures, f"duplicate capture at {frame}")
        captures[frame] = (ratio, float(fov))

    check(610000 in captures, "missing title selection")
    check(5800 in captures and 12600 in captures, "missing JERA1 shots")
    # SA's on-foot camera starts at 70 horizontal degrees for 4:3.
    for frame in (200000, *range(630000, 630010)):
        check(frame in captures, f"missing on-foot capture at {frame}")
        ratio, actual = captures[frame]
        expected = 2 * math.degrees(math.atan(math.tan(math.radians(35)) * ratio / (4 / 3)))
        check(abs(actual - expected) < .05, f"on-foot FOV {actual} at {frame}, expected {expected:.2f}")
    return captures


def verify(host, runtime):
    session = host.read_text(errors="replace").rsplit("HOST attaching pid=", 1)[-1]
    check("TEST private desktop" in session, "expected a background test")
    captures = verify_display(session)
    camera = check_camera.inspect(session, check_camera.reference(ROOT / "build/cinematics/jera1/camera.bin"),
                                  require_end=True)
    check_weather.verify(runtime)
    log = runtime.read_text(errors="replace")
    check("RADAR draw=hud" in log and "RADAR dictionary=" in log, "missing VCS radar")
    print(f"PASS Widescreen Fix, {len(captures)} display samples, FOV {captures[200000][1]:.2f}, "
          f"{camera['draws']} authored camera samples, max error {camera['maxErrorDegrees']:.6f} degrees")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", type=Path, default=ROOT / "build/sandbox/host.log")
    parser.add_argument("--runtime", type=Path, default=ROOT / "build/runtime.log")
    args = parser.parse_args()
    verify(args.host, args.runtime)
