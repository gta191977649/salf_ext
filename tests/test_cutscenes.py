"""Synthetic timing checks plus an optional integration audit of the locally built cache."""
import json
import math
from pathlib import Path
import struct
import sys
import unittest
import wave

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from tools.Assets import cutscenes as cs


class CameraTest(unittest.TestCase):
    def test_linear_and_bezier(self):
        self.assertEqual(cs.sample([(0, 10, 10, 10), (1, 14, 11, 14)], .5), [12])
        self.assertEqual(cs.sample([(0, 0, 0, 1), (1, 0, 1, 0)], .5), [.75])

    def test_cut_clamps_before_and_after_jump(self):
        keys = [(0, 0, 0, 0), (1, 1, 1, 1), (1.001, 5, 5, 5), (2, 6, 6, 6)]
        self.assertEqual(cs.sample(keys, -1), [0])
        self.assertEqual(cs.sample(keys, 1), [5])
        self.assertEqual(cs.sample(keys, 10), [6])

    def test_archive_rejects_bad_extent(self):
        with self.assertRaisesRegex(ValueError, "Bad MOCAP entry"):
            cs.jera1_entries({cs.MOCAP_DIR: cs.DIR_RECORD.pack(1, 2, b"JERA1.CAM"),
                              cs.MOCAP_IMG: bytes(2048)})

    def test_reject_nonmonotone_camera(self):
        curve = [(0., 45., 45., 45.), (1., 60., 60., 60.)]
        with self.assertRaisesRegex(ValueError, "Invalid CAM"):
            cs.write_camera(None, [curve[::-1], curve, curve, curve], [0, 0, 0])


OUT = cs.OUTPUT / "jera1"


@unittest.skipUnless((OUT / "manifest.json").is_file(), "Run tools/cutscenes.py to build the private cache")
class CacheTest(unittest.TestCase):
    def test_manifest(self):
        manifest = json.loads((OUT / "manifest.json").read_text("utf-8"))
        for key, digest in cs.MEMBERS.items():
            self.assertEqual(manifest["inputs"][key], digest)
        self.assertEqual(cs.cached(OUT, manifest["inputs"]), manifest["validation"])
        self.assertIsNone(cs.cached(OUT, {"MAIN.SCM": "modified"}))
        self.assertEqual(cs.digest(Path(cs.__file__)), manifest["inputs"]["cutscenes.py"])

    def test_camera_and_audio(self):
        data = (OUT / "camera.bin").read_bytes()
        magic, n, fps, duration = cs.CAM_HEADER.unpack_from(data)
        self.assertEqual((magic, n, fps), (b"CAM1", 8413, 60))
        self.assertAlmostEqual((n-1)/fps, duration, places=4)
        self.assertEqual(len(data), cs.CAM_HEADER.size + n*cs.CAM_RECORD.size)
        for frame in cs.CAM_RECORD.iter_unpack(data[cs.CAM_HEADER.size:]):
            self.assertTrue(all(math.isfinite(v) for v in frame))
            self.assertGreater(math.dist(frame[:3], frame[3:6]), 0.001)
            self.assertTrue(0 < frame[7] < 180)
            self.assertTrue(-1620 < frame[0] < -1590)
        with wave.open(str(OUT / "dialogue.wav"), "rb") as wav:
            self.assertEqual((wav.getframerate(), wav.getnchannels(), wav.getsampwidth()), (32000,2,2))
            self.assertLess(abs(duration - wav.getnframes()/wav.getframerate()), .05)
        cues = (OUT / "cues.tsv").read_text("utf-8").splitlines()
        self.assertEqual(len(cues), 34)
        for cue in cues:
            start, finish, key, text = cue.split("\t")
            self.assertTrue(0 <= int(start) < int(finish) <= duration * 1000)
            self.assertTrue(key and text)

    def test_actor_coverage(self):
        scene = json.loads((OUT / "scene.json").read_text("utf-8"))
        self.assertEqual(len(scene["actors"]["bindings"]), 7)
        self.assertEqual((OUT / "actors.ifp").read_bytes()[:4], b"ANP3")
        self.assertEqual(struct.unpack_from("<4sH", (OUT / "roots.bin").read_bytes()), (b"CSM1", 7))
        for actor in scene["actors"]["bindings"]:
            self.assertGreater(actor["comparedTracks"], 0)
            for suffix in (".dff", ".txd"):
                self.assertTrue((OUT / "models" / (actor["model"] + suffix)).is_file())

    def test_scripted_shots_and_speech(self):
        shots = json.loads((OUT / "script-cameras.json").read_text("utf-8"))
        self.assertEqual(shots["textKey"], "JER_A1")
        pairs = shots["cameraPairs"]
        self.assertEqual([r["phase"] for r in pairs], ["convoy"]*11 + ["exterior"]*2)
        self.assertEqual([r["interpolationMs"] for r in pairs if r["switchStyle"] == 1],
                         [7000, 2000, 5500, 4000, 25000])
        lines = json.loads((OUT / "exterior/bindings.json").read_text("utf-8"))
        self.assertEqual([row["id"] for row in lines], [*range(40,44),*range(50,61),*range(65,82)])
        for line in lines:
            with wave.open(str(OUT / line["file"]), "rb") as wav:
                self.assertEqual((wav.getframerate(), wav.getnchannels()), (12000,1))
                self.assertAlmostEqual(wav.getnframes()/wav.getframerate(), line["seconds"])


if __name__ == "__main__":
    unittest.main()
