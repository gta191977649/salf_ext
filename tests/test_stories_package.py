"""Exercise the native manifest and mod code in a private, disc-free SA tree."""
from pathlib import Path
import hashlib
import shutil
import struct
import subprocess
import tempfile
import unittest

from tools.Installer.model_names import ENTRY, directory, rename_text, rename_collisions, rename_frame
from tools.Installer.handling import compiled_rows, convert
from tools.Installer.sa_package import upgrade_elements
from tools.Installer.model_slots import definitions, plan, upgrade_foliage
from tools.Validation.check_element_slots import audit

BUILD = Path(__file__).resolve().parents[1] / 'build'
CHECK = BUILD / 'check_assets.exe'
LAB = BUILD / 'sandbox'


def extract(path, key):
    with path.open('rb') as stream:
        offset, size, _, _ = next(row for row in directory(stream) if row[-1] == key)
        stream.seek(offset * 2048)
        return stream.read(size * 2048)


def write_img(path, members):
    with path.open('wb') as stream:
        stream.write(struct.pack('<4sI', b'VER2', len(members)))
        offset = 1
        for name, data in members.items():
            count = len(data)//2048
            stream.write(ENTRY.pack(offset, count, 0, name.encode()))
            offset += count
        stream.seek(2048)
        for data in members.values():
            stream.write(data)


class PackageTests(unittest.TestCase):
    def test_lcs_light_plugin(self):
        from tools.Assets.distant_lights import chunks, steady_lights
        from tools.Installer.lcs_lights import attach, model_lights

        data = bytearray(640)
        struct.pack_into('<II', data, 56, 1, 100)
        struct.pack_into('<II', data, 84, 2, 192)
        struct.pack_into('<I', data, 100, 128)
        struct.pack_into('<B6xh', data, 145, 2, 0)
        data[192+20] = 1  # An unrelated particle, never a lamp.
        struct.pack_into('<3f4x4BB3x4f5B3xII', data, 256, 1, -2, 3, 255, 148, 52, 200, 0,
                         100, 18, 2, 8, 1, 1, 0, 40, 2, 320, 416)
        struct.pack_into('<24s', data, 336, b'coronastar')
        struct.pack_into('<24s', data, 432, b'shad_exp')
        lights = model_lights(data)[0]
        self.assertEqual(len(lights), 1)
        self.assertEqual(struct.unpack_from('<5B24s24s', lights[0][1], 20),
                         (0, 1, 0, 40, 0x42, b'coronastar'.ljust(24, b'\0'), b'shad_exp'.ljust(24, b'\0')))

        def chunk(tag, body):
            return struct.pack('<III', tag, len(body), 0x1803ffff) + body

        geometry = chunk(15, chunk(3, chunk(1294, b'binmesh')))
        clump = chunk(16, chunk(26, geometry * 2) + chunk(3, b''))
        out = attach(clump + bytes(256), lights)
        self.assertEqual(len(out), 12 + struct.unpack_from('<I', out, 4)[0])
        self.assertTrue(out.endswith(geometry + chunk(3, b'')))
        parts = [(12, len(out))]
        for wanted in (26, 15, 3, 0x253f2f8):
            parts = [(a, b) for i, j in parts for tag, a, b in chunks(out, i, j) if tag == wanted]
        (start, end), = parts
        self.assertEqual(list(steady_lights(out[start:end])), [((1, -2, 3), (255, 148, 52, 200), 100, 2)])
        with self.assertRaises(ValueError):
            attach(out, lights)
        data[145] = 3
        with self.assertRaises(ValueError):
            model_lights(data)

    def test_placements(self):
        line = '21, vcw11, 0, 1, 2, 3, 4, 5, 6, 7, -1\n'
        self.assertEqual(rename_text(line, {'vcw11': 'trailer'}), line.replace('vcw11', 'trailer'))

    def check_package(self, game, alias, model, texture):
        tag = 'gta' + game.lower()
        base = LAB / 'update' / tag
        if not (base/'data/gta.dat').is_file():
            self.skipTest(f'Needs a published {game} package')
        with tempfile.TemporaryDirectory(dir=BUILD, prefix='stories-test-') as scratch:
            host = Path(scratch)
            root = host/'update/renamed'
            live = root/'data/gta.dat'
            source = (base/'.install/stock.dat').read_text('ascii')
            text = source.replace(tag.upper(), 'RENAMED').replace('GTA3.IMG', 'CUSTOM.IMG')
            text = '# manual comment\n' + text.replace('IMG UPDATE', 'IMG   update')
            defaults = next(LAB / line.split()[-1] for line in source.splitlines()
                            if line.startswith('#STORIES DEFAULT '))
            for line in (text + '\n' + defaults.read_text().replace(tag.upper(), 'RENAMED')).splitlines():
                parts = line.split()
                if not parts or parts[0] not in ('#STORIES', 'IMG', 'IDE', 'IPL', 'COLFILE'):
                    continue
                if parts[0] == '#STORIES' and parts[1] in ('BIND', 'GAME'):
                    continue
                path = host / parts[-1]
                path.parent.mkdir(parents=True, exist_ok=True)
                src = LAB / parts[-1].replace('RENAMED', tag)
                if src.is_dir():
                    path.mkdir(exist_ok=True)
                elif path.suffix.lower() == '.ide' or parts[0] == '#STORIES':
                    if parts[1] == 'DEFAULT':
                        path.write_text(src.read_text().replace(tag.upper(), 'RENAMED'))
                    elif path.suffix.lower() == '.ide' or parts[1] in (
                            'MODEL_BINDINGS', 'HANDLING', 'MAIN_SCM', 'MISSION_INDEX', 'LCS_VEHICLES', 'LCS_SAMPLERS'):
                        shutil.copyfile(src, path)
                    else:
                        path.write_bytes(b'x')
                else:
                    path.write_bytes(b'x')
            live.write_text(text, 'ascii')
            before = live.read_bytes()
            dff = extract(base/'models/world.img', model)
            txd = extract(base/'models/gta3.img', texture)
            bound = next(host / row.split()[-1] for row in text.splitlines()
                         if row.startswith('IMG ') and row.endswith('CUSTOM.IMG'))
            world = next(host / row.split()[-1] for row in text.splitlines()
                         if row.startswith('IMG ') and row.endswith('\\WORLD.IMG'))
            for file, name, data in ((world, model, dff), (bound, texture, txd)):
                write_img(file, {name: data, 'next.dff': dff})
            for path in (root/'models').rglob('*.img'):
                if path.stat().st_size == 1:
                    write_img(path, {'unrelated.dff': dff})
            def run(action, success=True):
                result = subprocess.run([CHECK, action, game, host], capture_output=True, text=True)
                self.assertEqual(result.returncode == 0, success, result.stdout + result.stderr)
                return result.stdout
            run('--check-package')
            if '#STORIES LCS_SAMPLERS ' in text:
                table = next(host / line.split()[-1] for line in text.splitlines()
                             if line.startswith('#STORIES LCS_SAMPLERS '))
                data = table.read_bytes()
                table.write_bytes(data.split(None, 1)[0] + b' 64 4 4')
                run('--check-package', False)
                table.write_bytes(data)
                live.write_text('\n'.join(line for line in text.splitlines()
                                          if not line.startswith('#STORIES LCS_SAMPLERS ')) + '\n', 'ascii')
                run('--check-package')
                live.write_text(text, 'ascii')
            for folder, filename in [('Low', model), ('High', alias), ('Disabled', 'unused.dff')]:
                for game_folder in ('gtavcs', 'gtalcs'):
                    target = host/'modloader'/folder/game_folder
                    target.mkdir(parents=True)
                    if game_folder != tag:
                        (target/'wrong.dff').write_bytes(dff)
                        continue
                    (target/filename).write_bytes(dff + bytes(2048))
                    (target/texture).write_bytes(txd + bytes(2048))
            cfg = (root/'data/handling.cfg').read_text('latin1').splitlines()
            key = next(line.split()[2] for line in cfg if line.startswith(';STORIES ' + ('170 ' if game == 'VCS' else '0 ')))
            for i, line in enumerate(cfg):
                if line.startswith(key + '\t'):
                    fields = line.split()
                    fields[1] = '2345'
                    cfg[i] = '\t'.join(fields)
            (host/'modloader/High'/tag/'handling.cfg').write_text('\n'.join(cfg)+'\n', 'latin1')
            effective = Path(run('--check-mods').strip())
            self.assertEqual(before, live.read_bytes())
            self.assertIn('# manual comment', effective.read_text())
            for index, name, data in ((0, texture, txd), (1, model, dff)):
                img = effective.parent/f'{index}.img'
                self.assertEqual(extract(img, name), data + bytes(2048))
                self.assertEqual(extract(img, 'next.dff'), dff)
            for bad in [text + f'#STORIES GAME {game}\n', text.replace('WATER.DAT', '..\\WATER.DAT'),
                        text.replace('BIND MODELS', 'BIND UNKNOWN'), text + 'IMG MODELS\\EXTRA.IMG\n',
                        text.replace('WATER.DAT', 'MISSING.DAT')]:
                live.write_text(bad)
                run('--check-package', False)
            live.write_bytes(before)
            duplicate = host/'update/copy/data'
            duplicate.mkdir(parents=True)
            (duplicate/'gta.dat').write_bytes(before)
            run('--check-package', False)

    def test_world_collision_budget(self):
        from tools.Installer.model_names import rewrite_img
        def record(name):
            return struct.pack('<4sI22sH', b'COL3', 24, name.encode('ascii'), 42)
        with tempfile.TemporaryDirectory(dir=BUILD) as temp:
            source, target = Path(temp)/'map.img', Path(temp)/'merged.img'
            write_img(source, {'first.col': record('old').ljust(2048, b'\0'),
                               'keep.txd': b'X' * 2048,
                               'last.col': (record('b') + record('c')).ljust(2048, b'\0')})
            rewrite_img(source, target, {'old': 'new'}, combine_collisions=True)
            with target.open('rb') as stream:
                self.assertEqual([r[3] for r in directory(stream)], ['keep.txd', 'first.col'])
            self.assertEqual(extract(target, 'keep.txd'), b'X' * 2048)
            self.assertEqual(extract(target, 'first.col'),
                             (record('new') + record('b') + record('c')).ljust(2048, b'\0'))

    def test_full_stock(self):
        from tools.Installer.stock_slots import plan as plan_stock
        from tools.Validation.check_element_slots import stream_audit
        for title in ('gtavcs', 'gtalcs'):
            root = LAB/'update'/title
            if not (root/'data/full/weap.ide').is_file():
                self.skipTest('Requires both published stock slot packages')
            lines = (root/'data/gta.dat').read_text('ascii').splitlines()
            with tempfile.TemporaryDirectory(dir=BUILD) as temp:
                self.assertEqual(plan_stock(root, lines, Path(temp)), lines)
                self.assertFalse(list(Path(temp).iterdir()))
            result = audit(LAB, [root])['titles'][title]
            self.assertEqual(result['conflicts'], [])
            self.assertEqual(result['missing_stock'], 0)
            self.assertEqual(result['shared_names'], [])
            streams = stream_audit(LAB, root)
            self.assertEqual(streams['missing_members'], [])
            self.assertEqual(streams['shadowed_members'], [])
            self.assertLessEqual(streams['collision_slots'], 255)
            active = definitions(LAB, root)
            weapons = {slot for slot, defs in active.items() if slot >= 20000 and any(r[0] == 'weap' for r in defs)}
            self.assertEqual(len(weapons), 38 if title == 'gtavcs' else 34)

    def test_extended_vehicle_slots(self):
        root = LAB / 'update/gtavcs'
        if not (root / 'data/slots/models.tsv').is_file():
            self.skipTest('Requires the extended VCS sandbox')
        manifest = (root / 'data/gta.dat').read_text('ascii').splitlines()
        def role(key):
            path, = (LAB / line.split(None, 2)[2] for line in manifest if line.startswith(f'#STORIES {key} '))
            return path
        def vehicles(path):
            return {int(source): int(slot) for source, slot, kind in map(str.split, path.read_text().splitlines())
                    if kind == 'vehicle'}
        stock = definitions(LAB, LAB)
        loaded = definitions(LAB, root)
        slots = vehicles(role('MODEL_TABLE'))
        bases = vehicles(role('VEHICLE_BASES'))
        self.assertEqual(len(slots), 111)
        self.assertEqual(len(set(slots.values())), 111)
        self.assertEqual(slots.keys(), bases.keys())
        self.assertEqual((slots[233], slots[247]), (22233, 22247))
        for model in range(400, 612):
            self.assertEqual(stock[model], loaded[model])
        with role('HOST_GTA3_INDEX').open('rb') as stream:
            names = {entry[-1] for entry in directory(stream)}
        archive, = (LAB / line[4:] for line in manifest if line.startswith('IMG UPDATE') and line.endswith('GTA3.IMG'))
        with archive.open('rb') as stream:
            members = {entry[-1] for entry in directory(stream)}
        for source, slot in slots.items():
            self.assertNotIn(slot, stock)
            row, = loaded[slot]
            self.assertEqual(row[:2], ('cars', f'vs{source}'))
            self.assertIn(row[1] + '.dff', members)
            donor, = stock[bases[source]]
            self.assertIn(donor[1] + '.dff', names)
            self.assertNotIn(donor[1] + '.dff', members)

    def test_saddle_tracks(self):
        from tools.Assets.ped_skeleton import anim_records, tracks
        path = LAB / 'update/gtavcs/models/slots/baxter.img'
        if not path.is_file():
            self.skipTest('Requires the extended rider bank')
        data = extract(path, 'vcposes.ifp')
        bank = dict(anim_records(data[:8 + struct.unpack_from('<I', data, 4)[0]]))
        for mode, index, seat, ticks in [('on', 208, -1, 108), ('off', 212, 0, 72)]:
            original = tracks(bank[f'v{index}'])
            left = tracks(bank[f'js_{mode}_l'])
            right = tracks(bank[f'js_{mode}_r'])
            self.assertEqual(left.keys(), original.keys())
            self.assertEqual(right.keys(), original.keys())
            self.assertEqual(left[0][-1, 4], ticks)
            for tag in left:
                self.assertEqual(left[tag][:, :5].tolist(), original[tag][:, :5].tolist())
            self.assertEqual(left[0][seat, 5:].tolist(), [0, 0, 0])
            self.assertEqual(right[0][:, 5].tolist(), (-left[0][:, 5]).tolist())
            self.assertEqual(right[0][:, 6:].tolist(), left[0][:, 6:].tolist())

    def test_boat_profiles(self):
        root = LAB/'update/gtavcs'
        if not (root/'.install/source/handling.ps2').is_file() or not any(root.glob('*.iso')):
            self.skipTest('Requires the VCS US disc and converted vehicle inventory')
        with tempfile.TemporaryDirectory(dir=BUILD) as temp:
            cfg = Path(temp)/'handling.cfg'
            convert(root, 'VCS', cfg)
            boats = {}
            riders = {}
            rows = {}
            for row in cfg.read_text('latin1').splitlines():
                fields = row.split()
                if row.startswith(';STORIES '):
                    source, key = int(fields[1]), fields[2]
                elif row.startswith(';BOAT '):
                    self.assertNotIn(source, boats)
                    self.assertEqual(len(fields), 15)
                    boats[source] = list(map(float, fields[1:]))
                    rows[source] = key
                elif row.startswith(';JETSKI '):
                    riders[source] = struct.pack('<3f', *map(float, fields[1:]))
                elif row and row[0].isalnum():
                    rows[fields[0]] = fields
            self.assertEqual(len(boats), 15)
            self.assertEqual(riders, {233: struct.pack('<3f', .01, .01, .49)})
            self.assertAlmostEqual(boats[233][0], 1.0)
            self.assertAlmostEqual(boats[247][0], .66)
            # Hash all fourteen original float32 fields without either vector padding word.
            for source, digest in {
                233: '07499cf9cd6282710efe77096ff310ecf734f1f5a24a1e71424b4d3c21cbdef8',
                247: 'e8c04bc5b58a7843f7bc8370f00d5983414a3f17987d446c74e325de325ba9a8',
            }.items():
                self.assertEqual(hashlib.sha256(struct.pack('<14f', *boats[source])).hexdigest(), digest)
            self.assertEqual(int(rows[rows[233]][7]), 17)
            for actual, expected in zip(rows[rows[233]][21:28], [.2, 3, 0, .1, .1, 0, 0], strict=True):
                self.assertAlmostEqual(float(actual), expected)
            self.assertEqual(int(rows[rows[247]][7]), 20)

    def test_element_upgrade(self):
        with tempfile.TemporaryDirectory(dir=BUILD) as temp:
            root = Path(temp) / 'gtalcs'
            (root / '.install').mkdir(parents=True)
            (root / 'data').mkdir()
            stock = b'#STORIES GAME LCS\r\n'
            private = root / '.install/stock.dat'
            private.write_bytes(stock)
            (root / 'data/weapon.dat').touch()
            live = root / 'data/gta.dat'
            live.write_bytes(stock + b'# custom\r\n')
            with self.assertRaises(ValueError):
                upgrade_elements(root)
            self.assertTrue(live.read_bytes().endswith(b'# custom\r\n'))
            live.write_bytes(stock)
            upgrade_elements(root)
            upgrade_elements(root)
            self.assertEqual(private.read_bytes(), stock)
            self.assertEqual(live.read_bytes(), stock + b'#STORIES WEAPONS UPDATE\\GTALCS\\DATA\\WEAPON.DAT\r\n')

    def test_slot_allocation(self):
        with tempfile.TemporaryDirectory(dir=BUILD) as temp:
            base = Path(temp).resolve()
            package = base/'update/gtalcs'
            stage = base/'stage'
            (base/'data').mkdir()
            (base/'data/default.dat').write_text('')
            (base/'data/gta.dat').write_text('IDE data/stock.ide')
            (base/'data/stock.ide').write_text('objs\n123, stock, txd, 20, 0\nend\n')
            maps = stage/'data/maps'
            maps.mkdir(parents=True)
            (maps/'world.ide').write_text('objs\n123, dock, t, 20, 0\n456, gate, t, 20, 0\nend\n')
            (maps/'w0.ipl').write_text('inst\n123, dock, 0, 123, 3, 4, 0, 0, 0, 1, -1\nend\n')
            (maps/'bindings.tsv').write_text('building 123 12345678 123\n')
            (maps/'models.tsv').write_text('map\t123\t123\told\tdock\n')
            source = [r'IDE UPDATE\GTALCS\DATA\MAPS\WORLD.IDE', r'IPL UPDATE\GTALCS\DATA\MAPS\W0.IPL',
                      r'#STORIES BUILDINGS UPDATE\GTALCS\DATA\MAPS\BINDINGS.TSV',
                      r'#STORIES MODEL_BINDINGS UPDATE\GTALCS\DATA\MAPS\MODELS.TSV']
            result = plan(package, 'LCS', source, stage)
            self.assertTrue(all('\\SLOTS\\' in line for line in result))
            files = maps/'slots'
            self.assertEqual((files/'models.tsv').read_text(), 'map\t123\t20000\told\tdock\n')
            self.assertIn('20000, dock, 0, 123, 3', (files/'w0.ipl').read_text())
            self.assertEqual((files/'bindings.tsv').read_text(), 'building 123 12345678 20000\n')
            self.assertIn('456, gate, t, 20, 0', (files/'world.ide').read_text())
            self.assertIn('123, dock', (maps/'world.ide').read_text())
            (files/'world.ide').write_text('user edits')
            with self.assertRaises(ValueError):
                plan(package, 'LCS', source, stage)
            self.assertEqual((files/'world.ide').read_text(), 'user edits')

    def test_foliage_upgrade(self):
        from unittest.mock import patch

        with tempfile.TemporaryDirectory(dir=BUILD) as temp:
            base = Path(temp)
            root = base / 'update/gtavcs'
            maps = root / 'data/maps'
            private = root / '.install'
            maps.mkdir(parents=True)
            private.mkdir()
            manifest = root / 'data/gta.dat'
            manifest.write_text('IDE ' + str((maps / 'world.ide').relative_to(base)).upper() + '\n')
            original = 'objs\n19088, vcw6942, sample, 100.00, 2097156\nend\n'
            (maps / 'world.ide').write_text(original)
            (maps / 'models.tsv').write_text('canonical 0 19088 vcw6942 vcw6942 54bf8082 pm_offpalm\n')
            receipt = 'STORIES 1 VCS\n'
            for item in ('world.ide', 'models.tsv'):
                data = (maps / item).read_bytes()
                receipt += f'{hashlib.sha256(data).hexdigest()} {len(data)} data/maps/{item}\n'
            (private / 'package.sha256').write_text(receipt)
            (maps / 'world.ide').write_text(original + '# edit\n')
            with self.assertRaisesRegex(ValueError, 'Custom definitions'):
                upgrade_foliage(root)
            (maps / 'world.ide').write_text(original)
            game = bytearray(256)
            struct.pack_into('<III', game, 56, 1, 64, 96)
            struct.pack_into('<I', game, 104, 0x54bf8082)
            with patch('tools.Installer.model_names.game_data', return_value=game), \
                    patch('tools.Installer.model_names.lookup', return_value={0x54bf8082: 'pm_offpalm'}):
                upgrade_foliage(root)
                upgrade_foliage(root)
            self.assertEqual((maps / 'world.ide').read_text(), original)
            self.assertEqual((maps / 'slots/world.ide').read_text(), original.replace('2097156', '2113540'))
            self.assertIn('SLOTS', manifest.read_text())

    def test_slot_conflicts(self):
        with tempfile.TemporaryDirectory(dir=BUILD) as temp:
            base = Path(temp)
            title = base/'update/test'
            for folder, label in ((base, 'sa'), (title, 'story')):
                data = folder/'data'
                data.mkdir(parents=True)
                (data/'default.dat').write_text('IDE ' + (data/'cars.ide').relative_to(base).as_posix())
                (data/'gta.dat').write_text('# No additional placements')
                (data/'cars.ide').write_text(f'cars\n400, shared, {label}, car\nend\n')
            stats = audit(base, [title])['titles']['test']
            self.assertEqual(stats['conflicts'], [400])
            self.assertNotIn(400, stats['unused_in_ide'])
            self.assertEqual(stats['missing_stock'], 0)

    def test_handling(self):
        for title, count in [('VCS', 111), ('LCS', 81)]:
            root = LAB/'update'/('gta'+title)
            path = root/'.install/handling.cfg'
            if not path.is_file():
                self.skipTest('Requires the converted Stories tables')
            lines = path.read_text('latin1').splitlines()
            bindings = {int(f[1]): f[2] for line in lines if line.startswith(';STORIES ')
                        for f in [line.split()]}
            rows = {f[0]: f for line in lines if line and line[0].isalnum() for f in [line.split()]}
            self.assertEqual((len(rows), len(bindings), len(set(bindings.values()))), (210, count, count))
            self.assertTrue(all(len(row) == 36 for row in rows.values()))
            for record in compiled_rows(root, title == 'VCS'):
                source, mass, turn, accel, inertia, speed, _, _, brake, _, _, _, _, _, collision, drive, engine, gears, _ = record
                row = rows[bindings[source]]
                self.assertEqual(row[15:17], [drive, engine])
                self.assertEqual(int(row[11]), gears)
                for expected, value in [(mass, float(row[1])), (turn, float(row[2])),
                                        (accel, float(row[13])*.4/2500/(4 if drive == '4' else 2)),
                                        (inertia, float(row[14])), (speed, float(row[12])/180),
                                        (brake, float(row[17])/2500), (collision, float(row[29])*2000/mass)]:
                    self.assertAlmostEqual(expected, value, delta=max(1e-9, abs(expected)*1e-7))

    def test_lcs_transit_clumps(self):
        from tools.Assets import roster  # Registers the RenderWare tool paths.
        from tools.Assets.vehicle_rw import Rig, wheel_layout
        from tools.Installer.lcs_slots import articulate_ferry

        root = LAB / 'update/gtalcs'
        if not (root / 'data/paths/transit.dat').is_file():
            self.skipTest('Requires LCS transit package')

        def clump(name):
            data = extract(root / 'models/slots/gta3.img', name + '.dff')
            return Rig(data[:12 + struct.unpack_from('<I', data, 4)[0]])

        rail = clump('lsv197')
        for side in ('l', 'r'):
            self.assertIn(f'door_{side}f_dummy', rail.names)
        source = clump('lcm192')
        source.names[source.names.index('chassis_hi')] = 'boat'
        articulate_ferry(source)
        boat = clump('lsv192')
        from tools.Installer.model_names import game_data
        disc = game_data(root, 'LCS')
        table, = struct.unpack_from('<I', disc, 60)
        for model, rig in ((192, boat), (197, rail)):
            info, = struct.unpack_from('<I', disc, table + 4 * model)
            # These vehicles use code-driven lights, with no static effects.
            self.assertEqual(struct.unpack_from('<B6xh', disc, info + 17), (0, -1))
            for end, name in enumerate(('headlights', 'taillights')):
                point = info + 0x50 + 16 * end
                self.assertEqual(rig.records[rig.names.index(name)][36:48], disc[point:point+12])
        self.assertEqual(source.geometry, boat.geometry)
        self.assertEqual(source.parts, boat.parts)
        parts = {boat.names[i]: boat.geometry[g] for i, g, _ in boat.parts}
        for key in ('boat', 'door_front_dummy', 'door_back_dummy'):
            geo = parts[key]
            sphere, count = wheel_layout(geo)
            self.assertEqual(sphere + 24 + 24*count, 24 + struct.unpack_from('<I', geo, 16)[0])
        self.assertEqual(sum(struct.unpack_from('<I', geo, 28)[0] for key, geo in parts.items()
                             if key != 'boat_vlo'), 1028)

    def test_world_members(self):
        for game, original in [('gtavcs', 'city'), ('gtalcs', 'lcworld')]:
            root = LAB / 'update' / game
            if not (root/'models/world.img').exists():
                self.skipTest('Requires a converted world')
            bindings = [line.split() for line in (root/'data/maps/models.tsv').read_text().splitlines()]
            aliases = {r[3]: r[4] for r in bindings if r[3] != r[4]}
            self.assertTrue(aliases)
            self.assertTrue(all(r[3] == r[4] for r in bindings if r[1] == '-1' or r[5] == '00000000'))
            if game == 'gtavcs':
                variants = [r for r in bindings if r[1] == '544']
                self.assertEqual(len(variants), 23)
                self.assertTrue(all(r[3] == r[4] for r in variants))
            else:
                self.assertNotIn('lcp478', aliases)
            lights = {}
            if game == 'gtalcs' and (root / '.install/package.sha256').read_text().startswith(('STORIES 5 LCS', 'STORIES 6 LCS', 'STORIES 7 LCS', 'STORIES 8 LCS')):
                from tools.Installer import lcs_lights
                lights = lcs_lights.attachments(root)
            with (root/f'models/{original}.img').open('rb') as old, (root/'models/world.img').open('rb') as live:
                for a, b in zip(directory(old), directory(live), strict=True):
                    name = a[3]
                    old.seek(a[0]*2048)
                    live.seek(b[0]*2048)
                    data = old.read(a[1]*2048)
                    if name in lights:
                        data = lcs_lights.attach(data, lights[name])
                    if name.endswith('.dff') and name[:-4] in aliases:
                        new = aliases[name[:-4]]
                        data = rename_frame(data, name[:-4], new)
                        name = new + '.dff'
                    elif name.endswith('.col'):
                        data = rename_collisions(data, aliases)
                    self.assertEqual(b[3], name)
                    self.assertTrue(live.read(b[1]*2048) == data + bytes(-len(data) % 2048), name)

    def test_vcs(self):
        self.check_package('VCS', 'vcw1818.dff', 'dr_trailerpark.dff', 'vcs0.txd')

    def test_lcs_radar(self):
        from tools.Installer.lcs_package import VERSION
        root = LAB/'update/gtalcs'
        if not (root/'data/gta.dat').is_file():
            self.skipTest('Requires an installed LCS package')
        grid = root/'models/radar.img'
        source = root/'.install'/VERSION/'decoder/world/models/radar.img'
        with grid.open('rb') as stream:
            self.assertEqual(len(directory(stream)), 144)
        for i in range(144):
            key = f'radar{i:02}'
            tile = extract(grid, key+'.txd')
            self.assertEqual(tile[60:92].rstrip(b'\0'), key.encode())
            y, x = divmod(i, 12)
            if 2 <= x < 10 and 2 <= y < 10 and (x, y) != (6, 2):
                original = extract(source, f'radar{(y-2)*8+x-2:02}.txd')
                self.assertEqual(tile[92:], original[92:])
            else:
                self.assertEqual(tile[144:144+65536], b'\xff\xff\xff\0'*16384)
        icons = (root/'models/lcsicons.txd').read_bytes()
        rows = [line.split('\t') for line in (root/'data/lcsicons.tsv').read_text().splitlines()]
        self.assertEqual(len(rows), 53)
        self.assertEqual(sum(int(r[2]) for r in rows), 36)
        self.assertEqual(rows[39], ['40', 'radar_vincenzo', '1', 'Vincenzo Cilli'])
        for _, name, found, _ in rows:
            if found == '1':
                self.assertIn(name.encode().ljust(32, b'\0'), icons)

    def test_lcs_element_slots(self):
        root = LAB/'update/gtalcs'
        slots = root/'data/slots'
        if not (root/'data/gta.dat').is_file():
            self.skipTest('Requires an installed LCS package')
        catalog = definitions(LAB, root)
        manifest = (root/'data/gta.dat').read_text().splitlines()
        img, = [LAB / s[4:] for s in manifest if s.startswith('IMG UPDATE') and s.endswith('\\GTA3.IMG')]
        table, = [LAB / s.split()[-1] for s in manifest if s.startswith('#STORIES LCS_VEHICLES ')]
        with img.open('rb') as archive:
            members = {row[3] for row in directory(archive)}
        cars = [tuple(map(int, line.split())) for line in table.read_text().splitlines()]
        self.assertEqual({row[0] for row in cars}, set(range(130, 217)))
        self.assertEqual(len(cars), 87)
        for source, slot, donor in cars:
            self.assertEqual(slot, 27000 + source)
            self.assertEqual({row[:3] for row in catalog[slot]}, {('cars', f'lsv{source}', f'lsv{source}')})
            self.assertEqual({row[0] for row in catalog[donor]}, {'cars'})
            self.assertTrue({f'lsv{source}.dff', f'lsv{source}.txd'} <= members)
        peds = set()
        for file, total in [('pedmodels.tsv', 150), ('outfits.tsv', 16)]:
            rows = (slots/file).read_text().splitlines()
            self.assertEqual(len(rows), total)
            for row in rows:
                slot = int(row.split()[-1])
                self.assertTrue(28009 <= slot < 28265)
                self.assertEqual({entry[0] for entry in catalog[slot]}, {'peds'})
                peds.add(slot)
        self.assertEqual(len(peds), 166)
        ide, = [LAB / s[4:] for s in manifest if s.startswith('IDE UPDATE') and s.endswith('\\DOORS.IDE')]
        world = ide.read_text().splitlines()
        flags = {row[1]: int(row[4]) for line in world if line[:1].isdigit()
                 for row in [line.split(', ')] if len(row) in (5, 7)}
        self.assertTrue(flags['lcm609'] & 0x1000)
        self.assertFalse(flags['lcm536'] & 0x1000)
        revision = (root / '.install/package.sha256').read_text().splitlines()[0]
        revised = revision == 'STORIES 8 LCS'
        current = revised or revision in ('STORIES 6 LCS', 'STORIES 7 LCS')
        self.assertEqual(len(flags), 4046 if revised else 4825 if current else 5746)
        self.assertEqual(sum(bool(v & 0x800) for v in flags.values()), 26)
        self.assertTrue(flags['lcm1095'] & 0x800)
        if current:
            paired = {name: flag for name, flag in flags.items() if name.startswith('lcb') and not flag & 0x200000}
            self.assertEqual(list(paired.values()).count(0), 136)
            self.assertEqual(list(paired.values()).count(4), 220 if revised else 224)
            self.assertEqual(len(paired), 356 if revised else 360)
            self.assertEqual(sum(len(line.split(', ')) == 7 for line in world if line[:1].isdigit()),
                             54 if revised else 57)
            night = 'lcb19299' if revised else 'lcb18886'
            self.assertIn('20, 4', next(line for line in world if f', {night},' in line))
        self.assertEqual({name for name, flag in flags.items() if not (current and name.startswith('lcb'))
                          and not flag & 0x200000},
                         {f'lcm{weapon}' for weapon in range(258, 295)})
        self.assertIn(b'lcm609_dam', extract(img, 'lcm609.dff'))
        obj, = [LAB / s.split()[-1] for s in manifest if s.startswith('#STORIES OBJECT ')]
        profiles = {row[0]: int(row[8]) for line in obj.read_text().splitlines()
                    if line.startswith('lcm') for row in [line.split()]}
        self.assertEqual((profiles['lcm609'], profiles['lcm536']), (1, 20))

    def test_lcs_active_sector_pages_and_collision(self):
        root = LAB/'update/gtalcs'
        receipt = root/'.install/package.sha256'
        if not receipt.is_file() or not receipt.read_text().startswith('STORIES 8 LCS'):
            self.skipTest('Requires the regional LCS sector conversion')
        pages = [LAB / line[4:] for line in (root/'data/gta.dat').read_text().splitlines()
                 if line.startswith('IPL UPDATE\\') and line.endswith('.IPL')]
        self.assertEqual([p.name.lower() for p in pages], [f'w{i}.ipl' for i in range(7)])
        cells = set()
        links = 0
        for path in pages:
            rows = [line.split(', ') for line in path.read_text().splitlines() if line[:1].isdigit()]
            for row in rows:
                if not row[1].startswith('lcb'):
                    continue
                self.assertNotIn(row[1], cells)
                cells.add(row[1])
                if row[-1] != '-1':
                    lod = rows[int(row[-1])]
                    self.assertNotEqual(row[0], lod[0])
                    self.assertEqual(row[2:6], lod[2:6])
                    self.assertEqual(lod[-1], '-1')
                    links += 1
        self.assertEqual((len(cells), links), (3400, 547))
        data = extract(root/'models/full/world.img', 'lcworld.col')
        offset = triangles = spheres = 0
        while data[offset:offset+4] == b'COL3':
            size, raw = struct.unpack_from('<I22s', data, offset+4)
            key = raw.partition(b'\0')[0].decode('ascii')
            if key in cells:
                cells.remove(key)
                ns, _, count = struct.unpack_from('<3H', data, offset+72)
                verts, faces = struct.unpack_from('<2I', data, offset+96)
                spheres += ns
                triangles += count
                for i in range(count):
                    ids = struct.unpack_from('<3H', data, offset+4+faces+8*i)
                    a, b, c = [struct.unpack_from('<3h', data, offset+4+verts+6*j) for j in ids]
                    x, y, z = (b[k] - a[k] for k in range(3))
                    u, v, w = (c[k] - a[k] for k in range(3))
                    if y*w == z*v and z*u == x*w and x*v == y*u:
                        self.fail(f'{key} has a collapsed collision face at {i}')
            offset += 8 + size
        self.assertFalse(cells)
        self.assertEqual((triangles, spheres), (278825, 1207))

    def test_lcs_sector_sampling(self):
        from tools.Assets.distant_lights import chunks
        root = LAB/'update/gtalcs'
        receipt = root/'.install/package.sha256'
        if not receipt.is_file() or not receipt.read_text().startswith(('STORIES 7 LCS', 'STORIES 8 LCS')):
            self.skipTest('Requires LCS sector sampling data')
        self.assertIn('#STORIES LCS_SAMPLERS ', (root/'data/gta.dat').read_text())
        records = (root/'data/maps/samplers.tsv').read_text().splitlines()
        samplers = {row[0]: row[1:] for line in records if (row := line.split('\t'))}
        self.assertEqual(len(samplers), len(records))
        textures = 0
        with (root/'models/full/world.img').open('rb') as file:
            for sector, size, _, key in directory(file):
                if key[:-4] not in samplers and not (key.startswith('lcb') and key.endswith('.txd')):
                    continue
                file.seek(sector * 2048)
                data = file.read(size * 2048)
                at, end = 12, 12 + struct.unpack_from('<I', data, 4)[0]
                if key.endswith('.txd'):
                    for kind, a, _ in chunks(data, at, end):
                        if kind != 21:
                            continue
                        w, h, _, count = struct.unpack_from('<HHBB', data, a+12+80)
                        if count > 1:
                            self.assertEqual(count, max(w, h).bit_length(), key)
                            textures += 1
                    continue
                for kind in (26, 15, 8, 1):
                    at, end = next((a, b) for k, a, b in chunks(data, at, end) if k == kind)
                count, = struct.unpack_from('<I', data, at)
                self.assertEqual(count, len(samplers.pop(key[:-4])), key)
        self.assertFalse(samplers)
        self.assertGreater(textures, 0)

    def test_collision_only_models_have_no_surfaces(self):
        from tools.Assets.distant_lights import chunks
        root = LAB/'update/gtalcs'
        receipt = root/'.install/package.sha256'
        if not receipt.is_file() or not receipt.read_text().startswith(('STORIES 6 LCS', 'STORIES 7 LCS', 'STORIES 8 LCS')):
            self.skipTest('Requires converted LCS sector package')
        names = {row[4] for line in (root/'data/full/bindings.tsv').read_text().splitlines()
                 if (row := line.split())[3].startswith('lcp') or row[4].startswith('lcp')}
        self.assertEqual(len(names), 296)
        seen = set()
        with (root/'models/full/world.img').open('rb') as file:
            for sector, size, _, key in directory(file):
                if not key.endswith('.dff') or key[:-4] not in names:
                    continue
                file.seek(sector * 2048)
                data = file.read(size * 2048)
                at, end = 12, 12 + struct.unpack_from('<I', data, 4)[0]
                for kind in (26, 15, 1):
                    at, end = next((a, b) for k, a, b in chunks(data, at, end) if k == kind)
                self.assertEqual(struct.unpack_from('<2I', data, at + 4), (0, 0), key)
                seen.add(key[:-4])
        self.assertEqual(seen, names)

    def test_lcs(self):
        self.check_package('LCS', 'lcp448.dff', 'hangardoor1.dff', 'lct56.txd')
