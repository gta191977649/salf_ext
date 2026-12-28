import unittest

from tools.Validation.check_widescreen import verify_display


class Widescreen(unittest.TestCase):
    @staticmethod
    def log():
        def frame(key, fov):
            return f"DISPLAY frame={key} fix=1 size=1280x720 aspect=1.777778 fov={fov:.5f}"

        return "\n".join([
            "DISPLAY frame=620000 fix=1 size=1280x720 aspect=0.000000 fov=45.00000",
            frame(610000, 45), frame(5800, 51.77401), frame(12600, 40.75036),
            frame(200000, 86.07), *(frame(i, 86.07) for i in range(630000, 630010))
        ])

    def test_full_display_sequence(self):
        self.assertEqual(len(verify_display(self.log())), 14)

    def test_reject_inactive_or_wrong_ratio(self):
        for old, new in (("fix=1", "fix=0"), ("1.777778", "1.250000"), ("1280x720", "1024x768")):
            with self.subTest(change=new), self.assertRaises(ValueError):
                verify_display(self.log().replace(old, new))

    def test_reject_missing_or_repeated_capture(self):
        rows = self.log().splitlines()
        for log in ("\n".join(rows[:-1]), self.log() + "\n" + rows[-1]):
            with self.assertRaises(ValueError):
                verify_display(log)

    def test_reject_missing_or_double_fov_correction(self):
        for wrong in ("70.00000", "102.00000"):
            with self.subTest(fov=wrong), self.assertRaises(ValueError):
                verify_display(self.log().replace("86.07000", wrong))
