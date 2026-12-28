"""Compare the installed PC-style pack against the user's read-only PS2 disc."""
from pathlib import Path
import struct
import sys
import unittest
import zlib

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from tools.Assets.disc import Disc, ISO, u32

PACK = ROOT / 'build/sandbox/update/gtavcs'


class Timecycle(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.disc = Disc(ISO)
        cls.game = zlib.decompress(cls.disc.read(*cls.disc.locate('PS2/GAME.DTZ')))

    def test_weather(self):
        start = u32(self.game, 0xac)
        order = self.game[start:start + 512]
        exe, size = self.disc.locate('SLUS_215.90')
        self.assertGreaterEqual(size, 0x38b118)
        wind = self.disc.read(exe + 0x38b0f8, 32)
        self.assertEqual((PACK / 'data/weather.dat').read_bytes(), order + wind)
        self.assertTrue(set(struct.unpack('<256H', order)) <= {0, 1, 2, 3, 4, 5, 7})

    def test_pc_timecycle(self):
        start = u32(self.game, 0xb4) + 640
        raw = self.game[start:start + 192 * 64]
        self.assertEqual((PACK / '.install/source/timecyc.bin').read_bytes(), raw)
        columns = []
        cursor = 0
        for kind in 'B' * 33 + 'hh' + 'B' * 19 + 'ff':
            column = struct.Struct('<192' + kind)
            columns.append(column.unpack_from(raw, cursor))
            cursor += column.size
        self.assertEqual(cursor, len(raw))
        rows = [line.partition('//')[0].split() for line in
                (PACK / 'data/timecyc.dat').read_text('ascii').splitlines()]
        rows = [row for row in rows if row]
        self.assertEqual(len(rows), 192)
        for index, row in enumerate(rows):
            weather, hour = divmod(index, 24)
            expected = [col[hour * 8 + weather] for col in columns]
            for field in (27, 28, 29, 37):
                expected[field] /= 10
            expected[35:37] = reversed(expected[35:37])
            self.assertEqual(len(row), 56)
            self.assertEqual(struct.pack('<56f', *map(float, row)),
                             struct.pack('<56f', *expected), (weather, hour))

    def test_pc_layout(self):
        self.assertEqual((PACK / 'data/main.scm').read_bytes(),
                         self.disc.read(*self.disc.locate('MAIN.SCM')))
        for name in ('anim/ped.ifp', 'audio/JERA1.wav', 'models/gta3.img',
                     'data/gta_vcs.dat', 'data/vehicles.ide', 'text/american.gxt'):
            self.assertGreater((PACK / name).stat().st_size, 0, name)
        self.assertIn(r'IMG UPDATE\GTAVCS\MODELS\GTA3.IMG',
                      (PACK / 'data/gta_vcs.dat').read_text('ascii').splitlines())


if __name__ == '__main__':
    unittest.main()

