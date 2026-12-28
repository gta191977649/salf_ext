"""Regression checks for the in-game timing probe."""
import unittest

from tools.Validation.check_camera import compare_motion, inspect


class CameraTrace(unittest.TestCase):
    def setUp(self):
        self.track = [45.] * 30 + [60.] * 31
        self.lines = [f"VIEW {i * 16} {i} {fov} applied" for i, fov in enumerate(self.track)]

    def test_hard_cut_and_final_frame(self):
        with self.assertRaisesRegex(ValueError, "final sample|one second"):
            inspect("\n".join(self.lines[:-1]), self.track, require_end=True)
        result = inspect("\n".join(self.lines), self.track, require_end=True)
        self.assertEqual(result["fovChanges"], 1)
        self.assertEqual(result["draws"], 61)

    def test_repeated_frame_flicker(self):
        self.lines.insert(16, "VIEW 245 15 70 applied")
        with self.assertRaisesRegex(ValueError, "FOV mismatch"):
            inspect("\n".join(self.lines), self.track)

    def test_animation_rollback_even_when_camera_is_stable(self):
        rows = []
        for i, view in enumerate(self.lines[:-1]):
            rows.append(view)
            for actor in (17, 18):
                rows.append(f"POSE {actor} {i} {i} {i} 0 0 1 2 3")
        rows.append(self.lines[-1])
        report = inspect("\n".join(rows), self.track, poses=True)
        self.assertEqual(report["18"]["rewinds"], 0)
        rows[32] = "POSE 18 10 8 10 0 0 1 2 3"
        with self.assertRaisesRegex(ValueError, "Actor 18 rewound 1"):
            inspect("\n".join(rows), self.track, poses=True)

    def test_earlier_session_is_ignored(self):
        old = "HOST attaching pid=1\nVIEW 100 10 70 applied\n"
        inspect(old + "HOST attaching pid=2\n" + "\n".join(self.lines), self.track)

    def test_stale_skin_even_when_time_advances(self):
        rows = []
        for i, view in enumerate(self.lines[:-1]):
            rows.extend([view, f"POSE 17 {i} {i} 0 1 2 3 4 5", f"POSE 18 {i} {i} {i} 0 0 1 2 3"])
        rows.append(self.lines[-1])
        with self.assertRaisesRegex(ValueError, "stale skin"):
            inspect("\n".join(rows), self.track, poses=True)
        inspect("\n".join(rows), self.track, poses=True, roots={17: [(0., 1., 2.)] * len(self.track)})

    def test_rate_comparison_uses_pose_time(self):
        def pose(t):
            return (t, t, 2 * t, t, 0, 0, 1, 1 - t)
        reference = [pose(i / 2) for i in range(21)]
        other = [pose(i + .25) for i in range(10)]
        report = compare_motion(other, reference)
        self.assertEqual(report["paired"], 10)
        self.assertEqual(report["rightHand"]["p100mm"], 0)
        self.assertEqual(report["head"]["p100mm"], 0)
        with self.assertRaisesRegex(ValueError, "do not share"):
            compare_motion([pose(15), pose(16)], reference)
