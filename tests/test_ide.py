"""Check the mounted SA declarations against the US PS2 model table."""
import json
import struct
import unittest
import zlib
from pathlib import Path

from tools.Assets.disc import Disc, ISO, u32
from tools.Assets.ide import flags_for_sa

BUILD = Path(__file__).resolve().parents[1] / "build"
PACK = BUILD / "sandbox/update/gtavcs"


def read_json(path):
    return json.loads((BUILD / path).read_text(encoding="utf8"))


class MapDefinitions(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.game = zlib.decompress(Disc(ISO).file("PS2/GAME.DTZ"))
        cls.models = list(read_json("city/world.json")["models"].values())
        cls.models += read_json("player/baxter.json")["models"]
        # The scanner allocates free SA object slots in the order in which
        # models occur. Join the source definitions by PS2 ID, not old slots.
        objects = {int(i): int(slot) for _, slot, i in
                   map(str.split, (PACK / 'data/objects.tsv').read_text().splitlines())}
        definitions = read_json("script_assets/definitions.json")
        if set(objects) != {m['sourceId'] for m in definitions}:
            raise ValueError('Script model inventory differs from source')
        cls.models += [dict(m, id=objects[m['sourceId']]) for m in definitions]
        cls.slots = {}
        for group in ("city", "baxter"):
            with (PACK / "models" / (group + ".img")).open("rb") as img:
                magic, count = struct.unpack("<4sI", img.read(8))
                if magic != b"VER2":
                    raise ValueError("Invalid IMG")
                files = {img.read(32)[8:].split(b"\0")[0].decode().lower() for _ in range(count)}
            section = None
            for line in (PACK / "data/maps" / (group + ".ide")).read_text().splitlines():
                if "," not in line:
                    section = line
                    continue
                fields = [s.strip() for s in line.split(",")]
                slot, name, txd, distance, flags, *times = fields
                if int(slot) in cls.slots or section not in ("objs", "tobj"):
                    raise ValueError(line)
                if len(times) != (2 if section == "tobj" else 0):
                    raise ValueError(line)
                if name + ".dff" not in files or (txd != "generic" and txd + ".txd" not in files):
                    raise ValueError("Missing installed mesh or texture dictionary " + line)
                cls.slots[int(slot)] = (name, int(flags), float(distance), list(map(int, times)))

    def test_ps2_render_flags(self):
        for raw, expected in [(4, 1), (0x40, 4), (0x80, 8), (0x400, 64), (0x800, 128),
                              (0x2000, 512), (0x4000, 1024), (0x840, 132), (0x1333, 0)]:
            self.assertEqual(flags_for_sa(raw, []), expected)
        self.assertEqual(flags_for_sa(0, ["draw_last", "disable_backface_culling"]), 0x200004)
        self.assertEqual(flags_for_sa(0, [], "streetlamp1"), 0)
        self.assertEqual(flags_for_sa(0, [], "veg_palm04"), 0x4000)
        self.assertEqual(flags_for_sa(0, [], "veg_tree3"), 0x2000)
        self.assertEqual(flags_for_sa(0x10, [], "veg_palm04"), 0)

    def test_every_mounted_model(self):
        self.assertEqual(len(self.slots), len(self.models) + 4)  # Four office props from the cutscene archive.
        for name, flags, distance, times in self.slots.values():
            self.assertTrue(flags & 0x200000, name)
            if flags & 0x800:
                self.assertFalse(flags & 0x6600, name)
            self.assertGreaterEqual(distance, 4)
        seen = set()
        for m in self.models:
            name, flags, distance, times = self.slots[m["id"]]
            self.assertNotIn(m["id"], seen)
            seen.add(m["id"])
            addr = u32(self.game, u32(self.game, 60) + 4 * m["sourceId"])
            self.assertIn(self.game[addr + 16], (1, 3))
            raw, = struct.unpack_from("<H", self.game, addr + 58)
            self.assertEqual(m["rawFlags"], raw, name)
            self.assertEqual(name, m["name"])
            # Check independently of the converter's label lookup.
            expected = (raw & 4) >> 2 | (raw & 0x6cc0) >> 4
            if m["drawLastPass"]:
                expected |= 4
            self.assertEqual(flags & ~0x206800, expected, name)
            self.assertAlmostEqual(distance, m["drawDistance"], places=2)
            hours = list(struct.unpack_from("<ii", self.game, addr + 64)) if self.game[addr + 16] == 3 else []
            self.assertEqual(times, hours, name)
            if raw & 16 and m["mode"] not in ("underwater", "superlod"):
                self.assertEqual(m["mode"], "lod")
                self.assertGreater(distance, 299)

    def test_garage_doors(self):
        # The US garage table includes swing, sliding, spray and bomb shop doors.
        doors = {name for name, flags, _, _ in self.slots.values() if flags & 0x800}
        rows = [p for p in read_json("city/placements.json") if p.get("garageDoor")]
        self.assertEqual(len(rows), 10)
        self.assertEqual(doors, {p["name"] for p in rows})
        self.assertEqual({p["objectData"] for p in rows}, {0, 1, 3})
        profiles = {a[0]: a[1:] for line in (PACK / "data/object.dat").read_text().splitlines()
                    if (a := line.split())}
        for p in rows:
            self.assertEqual(p["kind"], "object")
            self.assertEqual(profiles[p["name"]][7:11], ["0", "4", "1", "0"])

    def test_timed_lods_and_shared_geometry(self):
        by_slot = {m["id"]: m for m in self.models}
        rows = read_json("city/placements.json")
        for r in rows:
            m = by_slot[r["slot"]]
            self.assertEqual((m["sourceId"], m["hours"]), (r["model"], r["hours"]))
        by_source = {p["model"]: p for p in rows if p["hours"]}
        self.assertEqual(len(by_source), 254)
        near, far = by_source[3014], by_source[3026]
        self.assertNotEqual(near["slot"], far["slot"])
        self.assertEqual(rows[near["parent"]], far)
        self.assertEqual(near["hours"], [19, 8])
        self.assertEqual(far["hours"], [19, 5])
