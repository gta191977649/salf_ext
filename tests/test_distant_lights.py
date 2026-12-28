"""VCS map 2DFX extraction and exterior placement checks."""
from pathlib import Path
import struct
import tempfile
import unittest

from tools.Assets import distant_lights


def effect(flash=0, flags=0x40):
    return struct.pack("<3fII4B4f5B51x", 2, 0, 3, 0, 76, 250, 160, 90, 200,
                       180, 4, 1.5, 1, flash, 0, 0, 0, flags)


def chunk(tag, data):
    return struct.pack("<III", tag, len(data), 0) + data


class DistantLights(unittest.TestCase):
    def test_near_only_and_other_effects(self):
        entries = [effect(1), effect(flags=0x20), effect(flags=0x48),
                   struct.pack("<3fII40x", 0, 0, 0, 10, 40), effect()]
        records = struct.pack("<I", len(entries)) + b"".join(entries)
        self.assertEqual(list(distant_lights.steady_lights(records)),
                         [((2, 0, 3), (250, 160, 90, 200), 180, 1.5)])

    def test_corrupt_extent(self):
        records = struct.pack("<I", 1) + effect()
        for malformed in (records[:3], records[:-1], records + b"x"):
            with self.assertRaises(ValueError):
                list(distant_lights.steady_lights(malformed))
        with self.assertRaises(ValueError):
            list(distant_lights.chunks(chunk(3, records), 0, len(records)))

    def test_placed_exterior_lights(self):
        data = struct.pack("<I", 1) + effect()
        for tag in (0x253F2F8, 3, 15, 26, 16):
            data = chunk(tag, data)
        directory = struct.pack("<4sIIHH24s", b"VER2", 1, 1, 1, 0, b"LAMP.DFF")
        with tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[1] / "build") as temp:
            pack = Path(temp)
            maps = pack / "data/maps"
            maps.mkdir(parents=True)
            (pack / "models").mkdir()
            (pack / "models/city.img").write_bytes(directory.ljust(2048, b"\0") + data.ljust(2048, b"\0"))
            (pack / "models/baxter.img").write_bytes(b"VER2" + bytes(4))
            (maps / "baxter.ide").write_text("")
            (maps / "city.ide").write_text("tobj\n1, lamp, light, 180, 0, 19, 6\nend\n")
            (maps / "index.json").write_text('{"ipl":["city.ipl"]}')
            rows = "1, lamp, 0, 12, 20, 30, 0, 0, 1, 0, -1\n1, lamp, 1, 8, 9, 0, 0, 0, 0, 1, -1\n"
            for name in ("city.ipl", "city99.ipl", "baxter.ipl"):
                (maps / name).write_text(rows)
            target = pack / "lights.dat"
            distant_lights.build(pack, target)
            self.assertEqual(target.read_text().splitlines(),
                             ["lamp 10.0 20.0 33.0 250 160 90 200 180.0 1.5 19 6"])
