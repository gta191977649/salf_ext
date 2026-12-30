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
from tools.Installer.lcs_runtime import (Cell, PHYSICAL_DRAW_DISTANCE, PASS_FLAGS, local,
                                         model_flags, object_profile)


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
    def test_pc_mipmaps_extend_only_the_missing_tail(self):
        from PIL import Image
        from tools.Installer.lcs_runtime import pc_mipmaps

        base = Image.new('RGBA', (16, 4), 'white')
        last = Image.new('RGBA', (8, 2), (0, 255, 0, 0))
        last.paste((255, 0, 0, 255), (0, 0, 8, 1))
        authored = [base, last]
        result = pc_mipmaps(authored)
        self.assertEqual(len(authored), 2)
        self.assertEqual(result[:2], authored)
        self.assertEqual([layer.size for layer in result[2:]], [(4, 1), (2, 1), (1, 1)])
        self.assertEqual(result[-1].getpixel((0, 0)), (255, 0, 0, 128))
        self.assertEqual(pc_mipmaps(result), result)
        self.assertEqual(pc_mipmaps([base]), [base])

    def test_cell_lods_use_local_indices_and_largest_visible_batch(self):
        from tools.Installer.lcs_runtime import link_cell_lods
        rows = [f'{i}, lcb{i}, 0, -1' for i in range(10)]
        batches = {i: ('indust', (32, 32, 0), layer, count) for i, layer, count in
                   [(4, 1, 30), (5, 3, 600), (6, 1, 60), (7, 3, 1200), (8, 3, 0)]}
        batches[9] = ('commer', (32, 32, 0), 1, 60)
        self.assertEqual(link_cell_lods(rows, batches, 5), {7})
        self.assertEqual(rows[7], '7, lcb7, 0, 1')
        self.assertTrue(all(r.endswith(', -1') for i, r in enumerate(rows) if i != 7))

    def test_opposite_surfaces_and_separate_layers(self):
        from tools.Installer.lcs_runtime import paired_faces
        p = [(0, 0, 0), (2, 0, 0), (0, 2, 0), (2, 2, 0)]
        opaque = [(0, 1, 2, 0)]
        glass = [(0, 1, 2, 1), (1, 2, 3, 1)]
        paired_faces([(3, p, opaque), (6, p, glass)])
        self.assertEqual(opaque, [(0, 1, 2, 0)])
        self.assertEqual(glass, [(0, 2, 1, 1), (1, 2, 3, 1), (1, 3, 2, 1)])
        back = [(0, 2, 1, 0)]
        self.assertFalse(paired_faces([(3, p, opaque), (6, [(x, y, .1) for x, y, _ in p], back)]))
        self.assertTrue(paired_faces([(6, p, opaque), (6, p, back)]))
        self.assertEqual(back, [(0, 2, 1, 0)])

    def test_timed_child_resource_without_instance_swap(self):
        from types import SimpleNamespace
        from tools.Installer.lcs_runtime import swap_groups
        data, archive = bytearray(900), bytearray(96)
        struct.pack_into('<II', data, 0x320, 1, 864)
        struct.pack_into('<BBH', data, 864, 0x86, 19, 123)
        struct.pack_into('<IH', archive, 32, 48, 1)
        struct.pack_into('<II', archive, 48, 302, 64)
        level = SimpleNamespace(data=data, archive=archive, sectors=[(32, 96)], swap_rows=[(0, 0x84, 20, 0)],
                                instances=[(-1, -1, 123, 301, 5), (-1, -1, 124, 302, 5)],
                                resource=lambda rid: (archive, 64, 0, 96))
        self.assertEqual(swap_groups(level), ({}, {(123, 301): (19, 6), (124, 302): (20, 4)}))

    def test_leeds_pass_and_damage_flags(self):
        self.assertEqual(PASS_FLAGS[2:], (1, 0, 68, 76, 4))
        data = bytearray(512)
        model = 160
        struct.pack_into('<BxH', data, model+52, 2, 0x4c1)
        self.assertEqual(model_flags(data, model), 0x20004c)
        self.assertEqual(model_flags(data, model, atomic=True), 0x20104c)
        data[model+52] = 1
        with self.assertRaises(ValueError):
            model_flags(data, model, atomic=True)

    def test_lcs_object_stride_and_effects(self):
        data = bytearray(512)
        struct.pack_into('<I', data, 116, 320)
        struct.pack_into('<h', data, 160+26, 2)
        def profile(mass, damage, flags=0):
            struct.pack_into('<7f3B', data, 384, mass, 7000, .99, .05, 11.2, 200, 1, damage, 1, 0)
            return object_profile(data, 160, flags)
        self.assertIsNone(profile(99999, 0))
        self.assertEqual(profile(700, 1, 0x1000).split()[7:10], ['1', '1', '0'])
        self.assertAlmostEqual(float(profile(700, 1).split()[4]), 50, places=4)
        for effect in (1, 3, 50, 60, 70, 80, 100):
            self.assertEqual(profile(700, effect).split()[7], '20')
        with self.assertRaises(ValueError):
            profile(700, 200)
        with self.assertRaises(ValueError):
            object_profile(data[:400], 160, 0)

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

    def test_flat_boxes_keep_only_real_wall_faces_after_compression(self):
        matrix = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]
        for thickness in (0, .001):
            cell = Cell((0, 0, 0))
            data = bytearray(148)
            struct.pack_into('<H', data, 74, 1)
            struct.pack_into('<I', data, 88, 116)
            struct.pack_into('<6fBB', data, 120, 1, 2, 3, 11, 2 + thickness, 7, 10, 0)
            cell.add(data, matrix)
            self.assertEqual(len(cell.vertices), 4)
            self.assertEqual(len(cell.triangles), 4)
            vertices = list(cell.vertices)
            for a, b, c, material in cell.triangles:
                self.assertEqual(len({a, b, c}), 3)
                self.assertEqual(material, 10)
                self.assertEqual({vertices[i][1] for i in (a, b, c)}, {256})

    def test_collinear_source_triangle_is_rejected_after_quantization(self):
        cell = Cell((0, 0, 0))
        matrix = [1, 0, 0, 0, 0, .1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]
        data = bytearray(152)
        struct.pack_into('<H', data, 76, 1)
        struct.pack_into('<2I', data, 96, 116, 140)
        struct.pack_into('<9h', data, 120, 0, 0, 0, 128, 1, 0, 256, 0, 0)
        struct.pack_into('<3HBB', data, 144, 0, 1, 2, 10, 0)
        cell.add(data, matrix)
        self.assertFalse(cell.triangles)
        self.assertFalse(cell.vertices)

    def test_shared_draw_prefers_owning_lod_without_merging_local_instances(self):
        from tools.Installer.lcs_runtime import redundant_draws
        copies = [('commer', 1, (0, 2.00051, 3), (False, True, True), None),
                  ('indust', 2, (0, 2.00049, 3), (True, True, True), None),
                  ('indust', 3, (0, 2.00049, 3), (True, True, True), None),
                  ('commer', 4, (0, 2.001, 3), (False, True, True), None)]
        candidates = {(3, ()): copies, (1, ()): copies[:1], (3, (20, 4)): copies[:1]}
        self.assertEqual(redundant_draws(candidates), {('commer', 1)})

    def test_shared_swap_retains_distinct_states_and_removes_untagged_copy(self):
        from tools.Installer.lcs_runtime import redundant_draws
        copies = [('commer', 1, (1, 2, 3), (True, True, True), None),
                  ('indust', 2, (1, 2, 3), (True, False, True), (11, 1)),
                  ('indust', 3, (1, 2, 3), (True, False, True), (11, 2)),
                  ('commer', 4, (1, 2, 3), (False, False, False), (11, 2))]
        self.assertEqual(redundant_draws({3: copies}), {('commer', 1), ('commer', 4)})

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

            stages = ('tables', 'models', 'world', 'radar_assets', 'animations', 'scenes', 'textures',
                      'particles', 'audio', 'runtime', 'host_files')
            with patch.multiple(package, LcsDisc=lambda path: object(), DISC_HASH=package.digest(image),
                                **{key: stage(key) for key in stages}), patch.object(package.shutil, 'disk_usage') as space:
                space.return_value.free = 5 << 30
                convert(image, work, None)
                self.assertEqual(calls[0], 'textures')
                records = (work/'files.lst').read_text().splitlines()[1:]
                self.assertEqual([row.split()[0] for row in records],
                                 ['tables', 'models2', 'world', 'radar', 'animation', 'animation',
                                  'textures', 'particles', 'audio', 'runtime15', 'host9'])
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
