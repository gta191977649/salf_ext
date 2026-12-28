"""Checks for the local player and Fort Baxter conversion. No game process needed."""
import json
import math
from pathlib import Path
import struct
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
CACHE = ROOT / "build/player"
sys.path.insert(0, str(ROOT))
from tools.Assets import player_assets as player
from tools.Assets import player_world as world


def unpack_img(blob):
    magic, count = struct.unpack_from("<4sI", blob)
    if magic != b"VER2" or not 0 < count <= len(blob)//32:
        raise ValueError("Invalid VER2 header")
    previous = (8 + count*32 + 2047) // 2048
    entries = {}
    for sector, size, _, name in struct.iter_unpack("<IHH24s", blob[8:8+count*32]):
        name = name.partition(b"\0")[0].decode("ascii")
        if name in entries or sector < previous or not size or (sector + size)*2048 > len(blob):
            raise ValueError("Invalid image entry")
        entries[name] = blob[sector*2048:(sector+size)*2048]
        previous = sector + size
    return entries


def split_cols(data):
    offset, cols = 0, {}
    while offset < len(data):
        magic, length, name = struct.unpack_from("<4sI22s", data, offset)
        name = name.partition(b"\0")[0].decode("ascii")
        end = offset + 8 + length
        if magic != b"COL3" or length < 112 or end > len(data) or name in cols:
            raise ValueError("Invalid COL3 model")
        cols[name] = data[offset:end]
        offset = end
    return cols


class FormatTests(unittest.TestCase):
    def test_quaternion(self):
        q = world.ipl_quaternion((0, 0, 90))
        self.assertAlmostEqual(q[2], -math.sqrt(0.5))
        point = world.transform((2, 0, 0), (0, 0, 0), q)
        self.assertAlmostEqual(point[0], 0)
        self.assertAlmostEqual(point[1], 2)
        pitch = world.transform((0, 1, 0), (0, 0, 0), world.ipl_quaternion((90, 0, 0)))
        self.assertAlmostEqual(pitch[2], 1)

    def test_reject_bad_records(self):
        with self.assertRaises(ValueError):
            unpack_img(b"VER2\x01\0\0\0")
        with self.assertRaises(ValueError):
            split_cols(b"COL3" + bytes(120))
        with self.assertRaises(ValueError):
            player.spawn_record(bytes(64))


@unittest.skipUnless((CACHE / "baxter.json").is_file(), "Run tools/player_assets.py first")
class ConvertedFiles(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        sys.path.insert(0, str(ROOT.parent / "MTA-VCS/tools"))
        cls.report = json.loads((CACHE / "player.json").read_text())
        cls.scene = json.loads((CACHE / "baxter.json").read_text())
        cls.entries = unpack_img((CACHE / "baxter.img").read_bytes())
        cls.cols = split_cols((CACHE / "baxter.col").read_bytes())

    def test_hashes(self):
        for name, sha in self.report["sha256"].items():
            self.assertEqual(sha, player.sha((CACHE / name).read_bytes()), name)

    def test_initpla(self):
        record = self.report["spawn"]
        self.assertEqual(record["global"], 677)
        self.assertEqual(record["fileOffset"], 260875)
        self.assertAlmostEqual(record["position"][0], -1709.469482, places=4)

    def test_skin(self):
        validation = player.verify_ped((CACHE / "victor.dff").read_bytes(), (CACHE / "victor.txd").read_bytes())
        self.assertEqual(validation["vertices"], validation["skinned"])
        self.assertEqual(validation["bones"], 32)
        self.assertEqual(len(validation["textures"]), 8)
        self.assertEqual(self.report["player"]["validation"], validation)

    def test_movement_tracks(self):
        from vcs_model_assets import SA_PED_BONES
        clips = (CACHE / "vcsvic.ifp").read_bytes()
        magic, length, name, count = struct.unpack_from("<4sI24sI", clips)
        self.assertEqual((magic, length, name.rstrip(b"\0"), count), (b"ANP3", len(clips)-8, b"vcsvic", 4))
        ptr, names = 36, set()
        for _ in range(count):
            label, tracks, size, flags = struct.unpack_from("<24s3I", clips, ptr)
            self.assertEqual(flags, 1)
            names.add(label.rstrip(b"\0").decode())
            ptr += 36
            end = ptr + tracks * 36 + size
            bones = set()
            for _ in range(tracks):
                _, mode, n, tag = struct.unpack_from("<24s3I", clips, ptr)
                self.assertIn(mode, (3, 4))
                self.assertGreater(n, 0)
                self.assertNotIn(tag, bones)
                bones.add(tag)
                ptr += 36
                frame_size = 10 if mode == 3 else 16
                times = [struct.unpack_from("<h", clips, ptr + i*frame_size + 8)[0] for i in range(n)]
                self.assertEqual(times, sorted(times))
                ptr += frame_size * n
            self.assertEqual(ptr, end)
            self.assertTrue({0, 1, 2, 41, 51} <= bones <= {t for t, _ in SA_PED_BONES})
        self.assertEqual(ptr, len(clips))
        self.assertEqual(names, set(self.report["player"]["locomotion"]["clips"]))

    def test_map(self):
        from vcs_model_assets import native_textures, vehicle_material_textures
        self.assertEqual(self.entries["bxbase.col"], (CACHE / "baxter.col").read_bytes().ljust(len(self.entries["bxbase.col"]), b"\0"))
        ids = {}
        for line in (CACHE / "baxter.ide").read_text().splitlines()[1:-1]:
            model_id, name, txd, _, _ = line.split(", ")
            self.assertNotIn(model_id, ids)
            self.assertTrue(15000 <= int(model_id) < 20000)
            ids[model_id] = name
            self.assertIn(name, self.cols)
            dff = self.entries[name + ".dff"]
            self.assertEqual(struct.unpack_from("<I", dff)[0], 0x10)
            if txd != "generic":
                raster = self.entries[txd + ".txd"]
                self.assertEqual(struct.unpack_from("<I", raster)[0], 0x16)
                self.assertFalse(vehicle_material_textures(dff) - native_textures(raster).keys(), name)
        self.assertEqual(len(ids), len(self.cols))
        self.assertEqual(len(ids), self.scene["modelCount"])
        placements = (CACHE / "baxter.ipl").read_text().splitlines()[1:-1]
        self.assertEqual(len(placements), self.scene["placementCount"])
        for line in placements:
            model_id, name, interior, *nums = line.split(", ")
            self.assertEqual(ids[model_id], name)
            self.assertEqual(len(nums), 8)
            self.assertAlmostEqual(sum(float(t)**2 for t in nums[3:7]), 1, places=7)
            self.assertIn(interior, ("0", "2"))
        office, = [p for p in self.scene["placements"] if p["interior"] == 2]
        self.assertEqual(office["entity"], 5793)
        self.assertEqual(office["name"], "bx6466")
        self.assertEqual(struct.unpack_from("<H", self.cols[office["name"]], 74)[0], 6)

    def test_ground(self):
        probes = [self.report["spawn"]["position"][:2] + [13.5854]]
        if self.scene["radius"] >= 320:
            probes += [(-1604.56, -132.32, 13.8043), (-1662.17, -261.515, 13.7053),
                       (-1615.72, -134.02, 13.7890), (-1522.05, -308.01, 13.8252),
                       (-1440, -315, 12.7391)]
        for x, y, expected in probes:
            heights = [z for p in self.scene["placements"] if p["interior"] == 0
                       for z, _, up in world.floors(self.cols[p["name"]], p["position"], p["rotationIPL"], (x, y))
                       if up]
            self.assertTrue(any(abs(h - expected - self.scene["zOffset"]) < 0.001 for h in heights),
                            (x, y, heights))


if __name__ == "__main__":
    unittest.main()

