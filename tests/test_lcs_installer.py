"""Synthetic PS2 directory, animation and private installer checks. No game data required."""
from pathlib import Path
import math
import struct
import tempfile
import unittest
from unittest.mock import patch
import zlib

from tools.Installer.lcs_disc import TABLES, directory, inflate
from tools.Installer.lcs_media import NAMED_BONES, position_sampler, records, transform
from tools.Installer.lcs_package import IMAGE, VERSION, convert, inventory, move_stage
from tools.Installer.lcs_runtime import Cell, PHYSICAL_DRAW_DISTANCE, local


def example():
    start = 256
    end = start + 4 + 20*sum(count for _, count, _ in TABLES)
    game = bytearray(end + 384)
    struct.pack_into('<I', game, 124, start)
    struct.pack_into('<II', game, start+16+3*20, 0, 2)
    struct.pack_into('<I', game, end+0xb8, end+192)
    struct.pack_into('<III', game, end+192, end+204, 1, 1)
    struct.pack_into('<II24s', game, end+204, 0, 2, b'player')
    archive = bytearray(4096)
    struct.pack_into('<4s4x4I', archive, 0, b'ldm\0', 2100, 2048, 2080, 5)
    return game, archive, end+204


class LcsReaderTests(unittest.TestCase):
    def test_status_publish_retries_sharing_violation(self):
        with tempfile.TemporaryDirectory() as folder:
            source, target = (Path(folder)/name for name in ('status.tmp','status'))
            target.write_bytes(b'previous')
            source.write_bytes(b'next')
            with patch.object(Path, 'replace', side_effect=[PermissionError(), None]) as publish, \
                    patch('tools.Installer.lcs_package.time.sleep') as sleep:
                move_stage(source, target, replace=True)
                self.assertEqual(publish.call_count, 2)
                sleep.assert_called_once_with(.1)
            self.assertEqual(target.read_bytes(), b'previous')
            move_stage(source, target, replace=True)
            self.assertEqual(target.read_bytes(), b'next')

    def test_collision_cells_fit_sa_work_buffers(self):
        self.assertLessEqual(PHYSICAL_DRAW_DISTANCE * 1.8, 300)
        cell = Cell((32, 32, 0))
        cell.sources = [(1, None)]
        cell.spheres = [(i, 1, 2, 3, 0, 1) for i in range(257)]
        cell.vertices = {(i, i+1, i+2): i for i in range(603)}
        cell.triangles = [(i, i+1, i+2, i%64) for i in range(601)]
        parts = list(cell.parts())
        self.assertEqual([len(p.spheres) for p in parts], [128, 128, 1])
        self.assertEqual([len(p.triangles) for p in parts], [600, 1, 0])
        self.assertEqual([s for p in parts for s in p.sources], cell.sources)
        self.assertEqual([s for p in parts for s in p.spheres], cell.spheres)

        def faces(part):
            points = list(part.vertices)
            return [(points[a], points[b], points[c], surface) for a, b, c, surface in part.triangles]
        self.assertEqual([f for p in parts for f in faces(p)], faces(cell))

    def test_collision_cell_preserves_rotated_world_coordinates(self):
        matrix = [0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1, 0, 110, 125, 5, 0]
        cell = Cell((96, 96, 0))
        self.assertEqual(local((1, 2, 3), matrix, cell.center), (12, 30, 8))
        data = bytearray(148)
        struct.pack_into('<H', data, 74, 1)
        struct.pack_into('<I', data, 88, 116)
        struct.pack_into('<6fBB', data, 120, 1, 2, 3, 4, 5, 6, 10, 0)
        cell.add(data, matrix)
        self.assertEqual(len(cell.triangles), 12)
        self.assertEqual(len(cell.vertices), 8)
        self.assertIn((12*128, 30*128, 8*128), cell.vertices)
        self.assertTrue(all(face[3] == 10 for face in cell.triangles))
        matrix[12] += 300
        with self.assertRaisesRegex(ValueError, 'quantized cell'):
            cell.add(data, matrix)

    def test_named_model_can_share_an_exact_stream(self):
        game, archive, _ = example()
        entries = directory(game, archive)
        self.assertEqual([(e.kind, e.slot, e.label) for e in entries], [('mdl', 3, ''), ('extra', 0, 'player')])
        self.assertEqual(entries[1].read(archive), archive)

    def test_partial_overlap_and_trailing_data(self):
        game, archive, extra = example()
        with self.assertRaisesRegex(ValueError, 'Unaccounted'):
            directory(game, archive + bytes(2048))
        struct.pack_into('<I', game, extra+4, 1)
        with self.assertRaisesRegex(ValueError, 'overlap'):
            directory(game, archive)

    def test_relocation_bounds_and_kind(self):
        game, archive, _ = example()
        struct.pack_into('<I', archive, 20, 6)
        with self.assertRaisesRegex(ValueError, 'header'):
            directory(game, archive)
        archive[:4] = b'xet\0'
        with self.assertRaisesRegex(ValueError, 'mdl'):
            directory(game, archive)

    def test_limits_and_iso_record(self):
        record = struct.pack('<4s4xI20x', b'GATG', 32)
        raw = zlib.compress(record)
        self.assertEqual(inflate(raw, b'GATG', 32), record)
        for bad in (raw[:-1], raw+b'\0', zlib.compress(record+b'x')):
            with self.assertRaises(ValueError):
                inflate(bad, b'GATG', 32)
        with self.assertRaises(ValueError):
            list(records(bytes([34])+bytes(31)+bytes([12, 1])))

    def test_bone_keys_and_composed_translation(self):
        self.assertEqual(NAMED_BONES[0xdf9eeb10], 0)
        self.assertEqual(NAMED_BONES[0x9a64d380], 2)
        sample = position_sampler([(0, (), (0, 0, 0)), (4, (), (2, 0, 0))], ())
        h = math.sqrt(.5)
        result = transform((0, 0, h, h), (4, 5, 6), sample(2))
        for actual, expected in zip(result, (4, 6, 6)):
            self.assertAlmostEqual(actual, expected)

    def test_wrong_source_and_unrelated_stage(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)/'gtalcs'
            work = root/'.install'/VERSION/'decoder'
            work.mkdir(parents=True)
            with self.assertRaisesRegex(ValueError, 'staging path'):
                convert(root/'game.zip', work, None)
            with self.assertRaisesRegex(ValueError, 'staging path'):
                convert(root/IMAGE, work.parent, None)
            (root/IMAGE).write_bytes(b'bad iso')
            with self.assertRaisesRegex(ValueError, 'Wrong or damaged'):
                convert(root/IMAGE, work, None)
            self.assertEqual((root/IMAGE).read_bytes(), b'bad iso')
            self.assertFalse((work/'files.lst').exists())

    def test_splash_precedes_model_conversion_without_reordering_receipt(self):
        from tools.Installer import lcs_package as package

        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)/'gtalcs'
            work = root/'.install'/VERSION/'decoder'
            work.mkdir(parents=True)
            image = root/IMAGE
            image.write_bytes(b'fixture')
            calls = []

            def stage(key):
                def generate(*args):
                    calls.append(key)
                    folder = next(arg for arg in args if isinstance(arg, Path) and arg.name == 'out')
                    (folder/key).write_bytes(b'fixture')
                return generate

            stages = ('tables', 'models', 'world', 'animations', 'scenes', 'textures',
                      'particles', 'audio', 'runtime', 'host_files')
            with patch.multiple(package, LcsDisc=lambda path: object(), DISC_HASH=package.digest(image),
                                **{key: stage(key) for key in stages}), patch.object(package.shutil, 'disk_usage') as space:
                space.return_value.free = 5 << 30
                convert(image, work, None)
                self.assertEqual(calls[0], 'textures')
                records = (work/'files.lst').read_text().splitlines()[1:]
                self.assertEqual([row.split()[0] for row in records],
                                 ['tables', 'models', 'world', 'animation', 'animation',
                                  'textures', 'particles', 'audio', 'runtime9', 'host7'])
                calls.clear()
                convert(image, work, None)
                self.assertFalse(calls)

    def test_inventory_detects_equal_length_corruption(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)/'asset.dat'
            path.write_bytes(b'abc')
            before = inventory(path.parent)
            path.write_bytes(b'xyz')
            self.assertNotEqual(inventory(path.parent), before)
