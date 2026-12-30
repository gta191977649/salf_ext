"""Exercise radio package generation with synthetic PS2 block pairs."""
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from tools.Installer import radio


class RadioCatalog(unittest.TestCase):
    def setUp(self):
        temp = TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name) / 'update' / 'gtalcs'
        self.audio = self.root / 'audio'

    def populate(self, folder, names):
        path = self.audio / folder
        path.mkdir(parents=True)
        for name in names:
            (path / f'{name}.vb').write_bytes(bytes(16384))

    def test_vice(self):
        self.populate('streams', ['NEWS_' + str(i) for i in range(1, 21)] +
                      list('ABCDEFGHI') + radio.ZONES)
        table = self.audio / 'radio.tsv'
        table.write_text(''.join(f'{i} {name} 16384\n' for i, name in enumerate('ABCDEFGHI')), 'ascii')
        text = radio.catalog(self.audio, 'VCS')
        self.assertIn('8, FEA_FM8, streams/I.vb\nend\noff\n9, FEA_NON', text)
        self.assertIn('29, -, streams/CROWD.vb', text)
        self.assertIn('52, -, streams/NEWS_20.vb', text)
        table.write_text('0 A 16384\n', 'ascii')
        with self.assertRaises(ValueError):
            radio.catalog(self.audio, 'VCS')

    def test_liberty_upgrade(self):
        self.populate('music', radio.LIBERTY)
        self.populate('news', ['news_' + ch for ch in 'abcdefghijklmn'])
        manifest = self.root / 'data/gta.dat'
        manifest.parent.mkdir()
        original = '#STORIES GAME LCS\n#STORIES AUDIO update/gtalcs/audio\n# manual line\n'
        manifest.write_text(original, 'ascii')
        radio.upgrade(self.root)
        file = self.root / radio.CATALOG
        text = file.read_text('ascii')
        self.assertIn('9, FEA_FM9, music/lcfr.vb\nend\noff\n10, FEA_NON', text)
        self.assertIn('46, -, news/news_n.vb', text)
        self.assertIn('# manual line', manifest.read_text('ascii'))
        file.write_text(text + '# custom\n', 'ascii')
        radio.upgrade(self.root)
        self.assertTrue(file.read_text('ascii').endswith('# custom\n'))
        self.assertEqual(manifest.read_text('ascii').count('#STORIES RADIO '), 1)
        (self.audio / 'music/head.vb').write_bytes(b'bad')
        with self.assertRaises(ValueError):
            radio.catalog(self.audio, 'LCS')
