"""Compare the installed, unmodified lab IFPs to the generated PS2 animation cache."""
import struct
import unittest

from tools.Assets import roster
from tools.Build.sandbox import SOURCE
from tools.Validation.check_ifp import BANK, DLC, stream_ifp

TAGS = {tag for tag, _ in roster.rw.SA_PED_BONES}


@unittest.skipUnless(BANK.exists(), "requires the prepared VCS lab")
class AnimationBanks(unittest.TestCase):
    def tracks(self, data):
        self.assertEqual(data[:4], b"ANP3")
        self.assertEqual(len(data), 8 + struct.unpack_from("<I", data, 4)[0])
        result = {}
        for name, clip in roster.anim_records(data):
            self.assertNotIn(name, result)
            offset = 36
            bones = set()
            for _ in range(struct.unpack_from("<I", clip, 24)[0]):
                kind, frames, bone = struct.unpack_from("<III", clip, offset + 24)
                self.assertIn(kind, (3, 4))
                self.assertIn(bone, TAGS, name)
                self.assertNotIn(bone, bones, name)
                bones.add(bone)
                self.assertGreater(frames, 0)
                offset += 36
                stride = 10 if kind == 3 else 16
                times = [struct.unpack_from("<H", clip, offset + i * stride + 8)[0] for i in range(frames)]
                self.assertEqual(times, sorted(times), name)
                offset += stride * frames
            self.assertEqual(offset, len(clip))
            result[name] = bones
        return result

    def test_ped_indices_and_motion_data(self):
        base = list(roster.anim_records((SOURCE / "anim/ped.ifp").read_bytes()))
        ped = list(roster.anim_records((DLC / "anim/ped.ifp").read_bytes()))
        moves = (roster.OUT / "moves.ifp").read_bytes()
        self.tracks(moves)
        converted = {key.removeprefix("ped_"): raw[24:] for key, raw in roster.anim_records(moves)}
        self.assertEqual([k for k, _ in base], [k for k, _ in ped])
        replaced = set()
        for (key, before), (_, after) in zip(base, ped):
            if key in converted:
                self.assertEqual(after[24:], converted[key], key)
                replaced.add(key)
            else:
                self.assertEqual(before, after, key)
        self.assertTrue({"walk_player", "run_player", "idle_stance"} <= replaced)
        self.assertGreaterEqual(len(replaced), 24)

    def test_gesture_ids_and_jaw_tag(self):
        rows = (DLC / "data/vcposes.tsv").read_text().splitlines()
        fields = [row.split() for row in rows]
        self.assertEqual(len(fields), 902)
        self.assertEqual({int(row[0]) for row in fields}, set(range(123)))
        self.assertEqual({int(row[1]) for row in fields}, set(range(563)))
        self.assertEqual(len({(r[0], r[1]) for r in fields}), len(fields))
        names = {r[6]: r[3] for r in fields}
        self.assertEqual(len(names), len(fields))
        self.assertEqual(names["v2"], "walk_civi")
        self.assertEqual(names["v2g30"], "walk_player")
        self.assertEqual(names["v2g83"], "lan_c1_zom_walk")
        tracks = self.tracks(stream_ifp(b"vcposes.ifp"))
        self.assertEqual(set(names), set(tracks))
        self.assertEqual(tracks[next(key for key in names if names[key] == "jaw_test")], {8})

    def test_office_skeletons(self):
        tracks = self.tracks(stream_ifp(b"vcoffice.ifp"))
        for key in ("csplr", "csjerry", "cs_swivchair"):
            self.assertEqual(tracks[key], TAGS, key)

