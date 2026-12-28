"""Regression checks for gameplay skins, independent of the cinematic FAC1 pass."""
import struct
import unittest

import numpy as np

from tools.Assets import ped_skeleton as rig, roster
from tools.Build.sandbox import BUILD, SOURCE
from vcs_traffic_animations import write_ifp
import check_cutscene_native as rw


class GameplayJaw(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.target = rig.neutral((SOURCE / 'anim/ped.ifp').read_bytes())

    def test_fill_motion_without_expanding_partial(self):
        sparse = [(0, (0, 0, 0, 1), ()), (70, (0, 0, 0, 1), ())]
        raw = write_ifp({'move': dict.fromkeys((0, 1, 2, 5, 41, 51), sparse),
                         'look': {4: sparse, 5: sparse}}, b'test')
        converted = dict(rig.anim_records(rig.retarget_bank(raw, self.target)))
        self.assertEqual(dict(rig.anim_records(raw))['look'], converted['look'])
        jaw = rig.tracks(converted['move'])[8]
        self.assertEqual(jaw[:, 4].tolist(), [0, 70])
        for k in jaw:
            np.testing.assert_allclose(rig.rotation(k[:4]), rig.rotation(self.target), atol=.0005)

    def test_animated_lip_skinning(self):
        # Evaluate two poses directly from the DFF bone palette. Motion relative
        # to the head must survive both the axis change and ANP3 quantisation.
        keys = [(0, tuple(rig.PS2_REST), ()), (30, (-.03, .706, .03, .706), ())]
        src = write_ifp({'partial': {8: keys}}, b'test')
        dst = rig.retarget_bank(src, self.target)
        for name in ('vcarmy', 'vcjerry', 'vcsarge', 'victor'):
            raw = (BUILD / 'player' / (name+'.dff')).read_bytes()
            adjusted = rig.retarget_model(raw, self.target)
            with self.assertRaises(ValueError):
                rig.retarget_model(adjusted, self.target)
            samples = []
            for data, bank in ((raw, src), (adjusted, dst)):
                clump = rw.part(data, 16)
                frames = rw.frame_tree(clump)
                slots = rw.palettes(clump)
                ids, weights, inv = rw.skin_arrays(rw.geometries(clump)[0])
                self.assertTrue(np.any((ids == slots[8]) & (weights > 0)))
                inv = inv.reshape(-1, 4, 4).transpose(0, 2, 1).astype(float)
                inv[:, 3] = [0, 0, 0, 1]
                parent, frame = next((p, m) for tag, p, m in frames if tag == 8)
                self.assertEqual(frames[parent][0], 5)
                np.testing.assert_allclose(frame @ inv[slots[8]], inv[slots[5]], atol=1e-5)
                clip = dict(rig.anim_records(bank))['partial']
                poses = []
                for k in rig.tracks(clip)[8]:
                    frame[:3, :3] = rig.rotation(k[:4])
                    poses.append(frame @ inv[slots[8]] @ np.linalg.inv(inv[slots[5]]))
                samples.append(poses)
            np.testing.assert_allclose(samples[0], samples[1], atol=.0006)
            self.assertGreater(np.max(np.abs(samples[1][1]-samples[1][0])), .03)

    def test_reject_truncated_track(self):
        raw = write_ifp({'partial': {8: [(0, tuple(rig.PS2_REST), ())]}}, b'test')
        with self.assertRaises(ValueError):
            rig.retarget_bank(raw[:-1], self.target)
        bad = bytearray(raw)
        struct.pack_into('<I', bad, 36+36+28, 8192)
        with self.assertRaises((ValueError, struct.error)):
            rig.retarget_bank(bad, self.target)
