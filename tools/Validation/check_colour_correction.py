"""Compare paired weather-probe readbacks against aap SkyGfx's display matrix."""
import argparse
from pathlib import Path

import numpy as np
from PIL import Image

from tools.Assets.disc import ROOT, check


def reference(rgb):
    r, g, b = rgb.transpose(2, 0, 1)
    y = (.299 * r + .587 * g + .114 * b) * (219 / 255) + 16
    cb = (-.168736 * r - .331264 * g + .5 * b) * 1.23
    cr = (.5 * r - .418688 * g - .081312 * b) * 1.23
    result = np.stack((y + 1.402 * cr, y - .344136 * cb - .714136 * cr, y + 1.772 * cb), axis=-1)
    return np.clip(np.rint(result), 0, 255)


def read(path):
    with Image.open(path) as image:
        return np.asarray(image.convert("RGB"), dtype=np.float64)


def verify(frames):
    for index, time in enumerate(("08:23", "19:15", "19:20"), start=630025):
        before = read(frames / f"{index}.bmp")
        after = read(frames / f"{index + 100}.bmp")
        check(before.shape == after.shape, f"{time} mismatched frame dimensions")
        check(before.max() - before.min() > 100, f"{time} insufficient scene contrast")
        error = np.abs(after - reference(before))
        check(error.max() <= 1, f"{time} maximum error {error.max()} exceeds one RGB level")
        print(f"PASS {time} {before.shape[1]}x{before.shape[0]} max={error.max():.0f} mean={error.mean():.6f}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("frames", nargs="?", type=Path, default=ROOT / "build/sandbox/probe")
    verify(parser.parse_args().frames)
