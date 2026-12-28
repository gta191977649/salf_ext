"""Audit the colour, far clip and radius of steady night lights in the converted VCS map offline."""
from collections import defaultdict
from pathlib import Path
import json
import math
import struct
import sys

from tools.Assets.player_world import transform


def chunks(data, start, end):
    while start < end:
        if end - start < 12:
            raise ValueError("Short map chunk")
        kind, size = struct.unpack_from("<II", data, start)
        start += 12
        if size > end - start:
            raise ValueError("Map chunk outside parent")
        yield kind, start, start + size
        start += size


def steady_lights(data):
    """Read the 76-byte SA light payload. Other 2DFX types stay with SA."""
    if len(data) < 4:
        raise ValueError("Missing 2DFX count")
    pos = 4
    for _ in range(struct.unpack_from("<I", data)[0]):
        if len(data) - pos < 20:
            raise ValueError("Short 2DFX entry")
        x, y, z, kind, size = struct.unpack_from("<3fII", data, pos)
        pos += 20
        if size > len(data) - pos:
            raise ValueError("Bad 2DFX length")
        if kind == 0 and size == 76:
            r, g, b, alpha, distance, _, radius, _, flash, _, _, _, flags = struct.unpack_from(
                "<4B4f5B", data, pos)
            if not all(map(math.isfinite, (x, y, z, radius, distance))):
                raise ValueError("Invalid 2DFX values")
            # SA's light flags 6 and 3 are AtNight and WithoutCorona respectively.
            if not flash and flags & 0x40 and not flags & 8 and alpha and radius > 0 and max(r, g, b):
                yield (x, y, z), (r, g, b, alpha), distance, radius
        pos += size
    if pos != len(data):
        raise ValueError("Invalid 2DFX count")


def model_lights(path):
    with path.open("rb") as image:
        magic, count = struct.unpack("<4sI", image.read(8))
        if magic != b"VER2" or count > 65536:
            raise ValueError(f"Invalid map IMG {path}")
        entries = image.read(32 * count)
        if len(entries) != 32 * count:
            raise ValueError("Short map directory")
        for offset, sectors, _, raw in struct.iter_unpack("<IHH24s", entries):
            name = raw.split(b"\0")[0].decode("ascii").lower()
            if not name.endswith(".dff"):
                continue
            image.seek(offset * 2048)
            data = image.read(sectors * 2048)
            if len(data) != sectors * 2048 or len(data) < 12:
                raise ValueError(f"Invalid map entry {name}")
            kind, size = struct.unpack_from("<II", data)
            if kind != 16 or size > len(data) - 12:
                raise ValueError(f"Bad clump {name}")
            # The converted map clumps have a single identity root.
            parts = [(12, size + 12)]
            for wanted in (0x1A, 0x0F, 3, 0x253F2F8):
                parts = [(a, b) for start, end in parts
                         for tag, a, b in chunks(data, start, end) if tag == wanted]
            for a, b in parts:
                for light in steady_lights(data[a:b]):
                    yield name[:-4], light


def build(pack: Path, target: Path):
    maps = pack / "data/maps"
    lights = defaultdict(list)
    hours = {}
    for bank in ("city", "baxter"):
        for name, light in model_lights(pack / f"models/{bank}.img"):
            lights[name].append(light)
        for line in (maps / f"{bank}.ide").read_text("ascii").splitlines():
            fields = [s.strip() for s in line.split(",")]
            if len(fields) == 7:
                hours[fields[1].lower()] = tuple(map(int, fields[-2:]))
    output = []
    # The active city IPLs already include Baxter. Ignore stale files left by older exports.
    for filename in json.loads((maps / "index.json").read_text("utf-8"))["ipl"]:
        if Path(filename).name != filename or not filename.endswith(".ipl"):
            raise ValueError("Invalid city IPL name")
        path = maps / filename
        for line in path.read_text("ascii").splitlines():
            fields = [s.strip() for s in line.split(",")]
            if len(fields) != 11 or int(fields[2]) != 0:
                continue
            name = fields[1].lower()
            for local, rgba, distance, radius in lights.get(name, ()):
                xyz = transform(local, tuple(map(float, fields[3:6])), tuple(map(float, fields[6:10])))
                output.append(" ".join(map(str, (name, *xyz, *rgba, distance, radius,
                                                 *hours.get(name, (0, 0))))))
    target.write_text("".join(line + "\n" for line in output), encoding="ascii")
    print(f"Indexed {len(output)} exterior 2DFX lights from the VCS map")


if __name__ == "__main__":
    build(Path(sys.argv[1]), Path(sys.argv[2]))
