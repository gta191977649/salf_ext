"""Trace the US PS2 vehicle inventory to the actual SA streaming archive."""
import csv
import json
from pathlib import Path
import struct
import subprocess
import tempfile
from collections import Counter

from tools.Assets import roster
from tools.Assets.vehicle_rw import CAR_DUMMIES, Rig, bind_hovercraft, bind_plane_wheels, children
from .story import BUILD, PACK

require = roster.require


def index(pack, image):
    count = roster.u32(image, 4)
    directory = (pack / 'models/gta3.dir').read_bytes()
    require(image[:4] == b'VER2' and len(directory) == count * 32, 'Vehicle IMG index')
    entries = {}
    for i in range(count):
        sector, length, name = struct.unpack_from('<II24s', directory, i * 32)
        require((sector, length, name) == struct.unpack_from('<II24s', image, 8 + i * 32), 'DIR mismatch')
        name = name.split(b'\0')[0].decode().lower()
        end = (sector + length) * 2048
        require(name not in entries and length and end <= len(image), 'Bad entry ' + name)
        entries[name] = (sector * 2048, end)
    return entries


def frames(dff):
    root = list(roster.rw.chunks(dff, 12, len(dff)))
    require(root[-1][0] == 3 and any(kind == 0x253F2FA and dff[p:p+3] == b'COL'
                                    for kind, p, _ in children(dff, root[-1])), 'Missing collision')
    data = children(dff, root[1])
    base = data[0][1]
    require(roster.u32(dff, base) == len(data) - 1, 'Bad frame count')
    points = {}
    for i, frame in enumerate(data[1:]):
        pos = base + 4 + 56 * i
        parent, = struct.unpack_from('<i', dff, pos + 48)
        require(-1 <= parent < i, 'Bad frame parent')
        for kind, p, end in children(dff, frame):
            if kind == 0x253F2FE:
                name = dff[p:end].split(b'\0')[0].decode().lower()
                # Boats can carry two separate exhaust outlets.
                if name in ('ped_frontseat', 'ped_backseat'):
                    require(name not in points, 'Duplicate attachment ' + name)
                points[name] = struct.unpack_from('<3f', dff, pos + 36)
    return points


def disc_models(pack, game, disc):
    # Independently decode each original clump, without the installer's SA
    # wheel or attachment pass. Never compare against an old vehicle pack.
    with (pack / '.install/streams.tsv').open(encoding='ascii') as f:
        hashes = {(row['type'], int(row['id'])): row['sha256']
                  for row in csv.DictReader(f, delimiter='\t') if row['type'] in ('xtx', 'mdl')}
    slots = {int(i): int(slot) for i, slot, kind in map(str.split, (pack / 'data/models.tsv').read_text().splitlines())
             if kind == 'vehicle'}
    with (pack / '.install/roster.tsv').open(encoding='ascii') as f:
        records = [r for r in csv.DictReader(f, delimiter='\t') if r['type'] == '6']
    require(len(slots) == 111 and len(records) == 111, 'Incomplete PS2 vehicle roster')
    with tempfile.TemporaryDirectory(dir=BUILD) as scratch, (disc / 'GTA3PS2.IMG').open('rb') as archive:
        work = Path(scratch)
        (work / 'game.dat').write_bytes(game.data)
        for record in records:
            i = int(record['id'])
            base = game.model(i)
            slot = roster.u32(game.data, base + 28) >> 16
            raw = game.stream_asset(archive, i)
            require(roster.sha(raw) == hashes['mdl', i] and
                    roster.sha(game.stream_asset(archive, roster.u32(game.data, game.stream + 8) + slot))
                    == hashes['xtx', slot], f'Invalid vehicle stream {i}')
            model = dict(id=i, name=record['model'], sourceSHA256=hashes['mdl', i],
                         chassis=roster.u32(game.data, base + 84),
                         wheelId=struct.unpack_from('<h', game.data, base + 0x270)[0],
                         wheelScale=struct.unpack_from('<ff', game.data, base + 88))
            collision = int(record['collision'])
            if not roster.u32(game.data, base + 20):
                donor = game.model(collision)
                require((i, collision) == (242, 224) and roster.u32(game.data, donor + 20)
                        and game.data[base+84:base+344] == game.data[donor+84:donor+344]
                        and game.data[base+624:base+626] == game.data[donor+624:donor+626],
                        'Unexpected shared collision')
            else:
                require(collision == i, f'Unexpected replacement collision {i}')
            require(record['status'] == 'converted' and i in slots, f'Missing vehicle {i}')
            (work / 'model.mdl').write_bytes(raw)
            path = work / 'model.dff'
            path.unlink(missing_ok=True)
            subprocess.run([BUILD / 'StoriesModel.exe', '-v', '36003', '-g', 'game.dat', 'model.mdl', path.name],
                           cwd=work, check=True, capture_output=True, timeout=45)
            model.update(sa=slots[i], stream=f'vcs{i}', geometry='disc', source=roster.clump(path))
            yield model


def audit(pack=PACK, cache=roster.OUT, iso=roster.DEFAULT_ISO, *, decoded=None):
    disc = roster.load_disc(iso, False)
    converted = cache / 'converted'
    game = roster.GameData(disc)
    native = (pack / '.install/runtime.lst').is_file()
    if native:
        models = list(disc_models(pack, game, disc)) if decoded is None else decoded
    else:
        models = [m for m in json.loads((cache / 'roster.json').read_text())['models'] if m['kind'] == 'vehicle']
    ids = {i for i in range(game.model_count) if game.model(i) and game.data[game.model(i) + 16] == 6}
    require(ids == {m['id'] for m in models} and len(ids) == len(models), 'Incomplete vehicle inventory')
    rows = {int(parts[0]): parts for line in (pack / 'data/vehicles.ide').read_text('latin1').splitlines()
            if (parts := line.lower().split(','))[0].isdigit()}
    mappings = {int(i): int(slot) for line in (pack / 'data/models.tsv').read_text().splitlines()
                for i, slot, kind in [line.split()] if kind == 'vehicle'}
    require(len(set(mappings.values())) == len(mappings) and
            mappings == {m['id']: m['sa'] for m in models if 'sa' in m}, 'Invalid vehicle slots')
    image = (pack / 'models/gta3.img').read_bytes()
    entries = index(pack, image)

    def member(name, kind):
        start, end = entries[name]
        what, size = struct.unpack_from('<II', image, start)
        require(what == kind and start + size + 12 <= end, 'Invalid ' + name)
        return image[start:start + size + 12]

    results = []
    with (disc / 'GTA3PS2.IMG').open('rb') as archive:
        for m in models:
            i = m['id']
            base = game.model(i)
            if native:
                source = m.get('source')
            else:
                raw = game.stream_asset(archive, i)
                require(roster.sha(raw) == m['sourceSHA256'] and raw == (converted / f'm{i}.mdl').read_bytes(),
                        f'Vehicle {i} source mismatch')
                slot, = struct.unpack_from('<h', game.data, base + 30)
                tx = roster.u32(game.data, game.stream + 8) + slot if slot >= 0 else 0
                if tx:
                    payload = game.stream_asset(archive, tx)
                    require(payload == (converted / f't{tx}.tex').read_bytes(), f'Vehicle {i} texture source')
                require(tx == m['tx'], f'Vehicle {i} texture slot')
                source = roster.clump(converted / f'm{i}.dff')
                require(roster.u32(source, 0) == 16, f'Invalid converted mesh {i}')
            result = dict(vcs=i, model=m.get('name') or Rig(source).names[0], sa=m.get('sa', ''), geometry=m.get('geometry', 'pending'),
                          dff='', txd='', textures='', front_seat='', rear_seat='', doors='', restored='',
                          issue=m.get('pending', ''), source_sha256=m['sourceSHA256'])
            results.append(result)
            if i not in mappings:
                continue
            row = rows[mappings[i]]
            require(row[2] == m['stream'], f'Vehicle {i} IDE mismatch')
            dff = member(row[1] + '.dff', 16)
            textures = roster.rw.native_textures(member(row[2] + '.txd', 22))
            missing = roster.rw.vehicle_material_textures(dff) - textures.keys()
            require(not missing - {'vehiclelights128', 'vehiclelightson128', 'vortex128x64'},
                    f'Vehicle {i} missing textures {missing}')
            points = frames(dff)
            seat = 0x60 if m['chassis'] in (1, 2) else 0xa0
            if not native or any(struct.unpack_from('<3f', game.data, base + seat)):
                require('ped_frontseat' in points, f'Vehicle {i} missing front seat')
            elif 'ped_frontseat' not in points:
                require('ped_frontseat' not in Rig(source).names, 'Dropped source seat')
                result['issue'] = 'No front seat in source'
            result.update(dff=row[1], txd=row[2], textures=len(textures), front_seat=points.get('ped_frontseat', ''),
                          rear_seat=points.get('ped_backseat', ''), doors=sum(k.startswith('door_') and
                          k.endswith('_dummy') for k in points))
            if native and row[3] in ('car', 'quad', 'mtruck', 'trailer', 'plane'):
                anchors = {f'wheel_{side}{axle}_dummy' for side in 'lr' for axle in 'fb'}
                require(anchors <= points.keys(), f'Vehicle {i} missing suspension anchors {anchors - points.keys()}')
            if native and row[3] == 'plane':
                require(bind_plane_wheels(dff) == dff, f'Plane {i} unstable landing gear')
                original = Rig(source)
                if 'wheel_front_dummy' in original.names:
                    output = Rig(dff)
                    expected = Rig(bind_plane_wheels(source))
                    # StoriesModel supplies the mesh. The installer adds the
                    # COL3 extension validated separately by frames().
                    expected.extension = output.extension
                    require(expected.serialize() == dff, f'Plane {i} landing gear source')
                    require(output.parts == original.parts and output.geometry == original.geometry,
                            f'Plane {i} altered wheel meshes')
                    for end in 'fb':
                        left, right = (points[f'wheel_{side}{end}_dummy'] for side in 'lr')
                        require(left[0] < 0 < right[0] and max(abs(a - b) for a, b in
                                zip((-left[0], *left[1:]), right)) < .01, f'Plane {i} asymmetric wheel centers')
                    require(points['wheel_rf_dummy'][1] > points['wheel_rb_dummy'][1],
                            f'Plane {i} reversed axles')
            if native and mappings[i] == 539:
                require(row[3] == 'plane' and 'gear_l' in points, f'Vehicle {i} missing Vortex panel')
                output = Rig(dff)
                pivot = output.names.index('gear_l')
                require(output.names.count('gear_l') == 1 and
                        struct.unpack_from('<i', output.records[pivot], 48)[0] == 0 and
                        not any(f == pivot for f, _, _ in output.parts), 'Invalid Vortex panel pivot')
                # StoriesModel emits the clump before the installer embeds COL3.
                # frames() checked the installed collision extension separately.
                converted_rig = Rig(bind_hovercraft(source))
                converted_rig.extension = output.extension
                require(converted_rig.serialize() == dff and bind_hovercraft(dff) == dff,
                        'Vortex conversion differs from installed model')
            if native and m['chassis'] == 9:
                require(row[3] == 'quad' and all(abs(float(row[12 + j]) - scale) < .00001
                                                for j, scale in enumerate(m['wheelScale'])),
                        f'Vehicle {i} incorrect quad chassis or wheel scale')
                original, output = Rig(source), Rig(dff)
                for name in anchors:
                    frame = output.names.index(name)
                    require(struct.unpack_from('<i', output.records[frame], 48)[0] == 0,
                            f'Vehicle {i} {name} must be relative to the root')
                    parent = original.names.index(name.removesuffix('_dummy'))
                    pos = [0., 0., 0.]
                    while parent:
                        x, y, z, idx = struct.unpack_from('<3fi', original.records[parent], 36)
                        require(0 <= idx < parent, f'Invalid source wheel hierarchy {i}')
                        pos = [a + b for a, b in zip(pos, (x, y, z))]
                        parent = idx
                    require(all(abs(a-b) <= .0001 for a, b in zip(pos, points[name])),
                            f'Vehicle {i} {name} differs from PS2')
                wheel = output.names.index('wheel')
                require([f for f, _, _ in output.parts if output.names[f].startswith('wheel')] == [wheel]
                        and struct.unpack_from('<i', output.records[wheel], 48)[0] == output.names.index('wheel_rf_dummy'),
                        f'Vehicle {i} invalid wheel atomic')
            if m['geometry'] != 'disc':
                require(dff == roster.clump(roster.VEH / (m['name'] + '.dff')), f'Vehicle {i} compatibility mesh')
                result['issue'] = 'Compatibility body'
                continue
            if native:
                require(not (Counter(Rig(source).geometry) - Counter(Rig(dff).geometry)),
                        f'Vehicle {i} missing original geometry')
            else:
                require(roster.sha(source) == m['meshSHA256'], f'Vehicle {i} converted geometry')
            if m['chassis'] != 0:
                continue
            rig = Rig(source)
            dz = 0.
            if not native and 'forks1' in rig.names:
                # bind_forks shifts every body attachment by the suspension correction.
                wheels = ('wheel_lf_dummy','wheel_rf_dummy','wheel_lb_dummy','wheel_rb_dummy')
                dz = sum(points[w][2] - struct.unpack_from('<f', rig.records[rig.names.index(w)], 44)[0]
                         for w in wheels) / len(wheels)
            restored = []
            for name, offset in CAR_DUMMIES.items():
                expected = struct.unpack_from('<3f', game.data, base + offset)
                if not any(expected):
                    continue
                expected = (expected[0], expected[1], expected[2] + dz)
                require(name in points and all(abs(a-b) <= .001 for a, b in zip(points[name], expected)),
                        f'Vehicle {i} {name} differs from PS2 data')
                if name not in rig.names:
                    restored.append(name)
            result['restored'] = ' '.join(restored)
    return results


def report(results, output):
    output.parent.mkdir(parents=True, exist_ok=True)
    with output.open('w', newline='', encoding='utf-8-sig') as f:
        writer = csv.DictWriter(f, fieldnames=results[0].keys())
        writer.writeheader()
        writer.writerows(results)
    print('Vehicle geometry', dict(Counter(r['geometry'] for r in results)))
    print('Restored', dict(Counter(n for r in results for n in r['restored'].split())))
    print('Pending', [r['vcs'] for r in results if r['geometry'] == 'pending'])
    print(output)


if __name__ == '__main__':
    report(audit(), BUILD / 'vehicle-audit/vehicles.csv')
