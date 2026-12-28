"""Trace the US PS2 vehicle inventory to the actual SA streaming archive."""
import csv
import json
import struct
from collections import Counter

from tools.Assets import roster
from tools.Assets.vehicle_rw import CAR_DUMMIES, Rig, children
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


def audit(pack=PACK, cache=roster.OUT, iso=roster.DEFAULT_ISO):
    disc = roster.load_disc(iso, False)
    converted = cache / 'converted'
    game = roster.GameData(disc)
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
            require('ped_frontseat' in points, f'Vehicle {i} missing front seat')
            result.update(dff=row[1], txd=row[2], textures=len(textures), front_seat=points['ped_frontseat'],
                          rear_seat=points.get('ped_backseat', ''), doors=sum(k.startswith('door_') and
                          k.endswith('_dummy') for k in points))
            if m['geometry'] != 'disc':
                require(dff == roster.clump(roster.VEH / (m['name'] + '.dff')), f'Vehicle {i} compatibility mesh')
                result['issue'] = 'Compatibility body'
                continue
            require(roster.sha(source) == m['meshSHA256'], f'Vehicle {i} converted geometry')
            if m['chassis'] != 0:
                continue
            rig = Rig(source)
            dz = 0.
            if 'forks1' in rig.names:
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
