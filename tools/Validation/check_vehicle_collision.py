"""Compare the active Stories vehicle clumps and geometry against the local US discs."""
import argparse
import math
from pathlib import Path
import struct
import sys
from collections import Counter

from tools.Assets.disc import ROOT, check, u32
from tools.Installer.model_names import game_data


def verify_col(data, addr, col, lcs, counts):
    VEHICLE_SURFACES = {0: 0, 5: 4, 6: 63, 7: 45, 8: 66, 17: 62}
    check(col[:4] == b'COL3' and u32(col, 4) + 8 == len(col), 'COL3 length')
    check(col[32:72] == data[addr+16:addr+28] + data[addr+32:addr+44] + data[addr:addr+16], 'Bounds')
    a, b, c = struct.unpack_from('<3H', data, addr + 48)
    ns, nb, nt = (a, b, c) if lcs else (c, a, b)
    check(struct.unpack_from('<3H', col, 72) == (ns, nb, nt), 'Primitive counts')
    counts.update(spheres=ns, boxes=nb, faces=nt)
    delta = 4 if lcs else 0
    for n, src, dst, step, size in ((ns, 56, 84, 32, 20), (nb, 64, 88, 48, 28)):
        for i in range(n):
            p = u32(data, addr + src + delta) + i*step
            q = u32(col, dst) + 4 + i*size
            shape = data[p:p+16] if size == 20 else data[p:p+12] + data[p+16:p+28]
            check(col[q:q+size-4] == shape, 'Primitive coordinates')
            check(col[q+size-4] == VEHICLE_SURFACES[data[p+step-16]] and
                  col[q+size-3] == data[p+step-15], 'Surface or piece')
    for i in range(nt):
        p = u32(data, addr + 76 + delta) + i*8
        q = u32(col, 100) + 4 + i*8
        check(col[q+6] == VEHICLE_SURFACES[data[p+6]], 'Face material')
        for j in range(3):
            old, = struct.unpack_from('<H', data, p + j*2)
            new, = struct.unpack_from('<H', col, q + j*2)
            u = u32(data, addr + 72 + delta) + old
            v = u32(col, 96) + 4 + new*6
            check(old == new*6 and data[u:u+6] == col[v:v+6], 'Triangle order or vertex')


def world_materials(path):
    from tools.Installer.model_names import directory
    counts = Counter()
    with path.open('rb') as stream:
        for sector, size, flags, name in directory(stream):
            if not name.endswith('.col'):
                continue
            stream.seek(sector * 2048)
            data = stream.read(size * 2048)
            check(not flags and len(data) == size * 2048, 'World collision sector')
            pos = 0
            while data[pos:pos+4] == b'COL3':
                end = pos + 8 + u32(data, pos + 4)
                check(pos + 120 <= end <= len(data), 'World collision size')
                nums = struct.unpack_from('<3H', data, pos + 72)
                for n, ptr, delta, step in zip(nums, (84, 88, 100), (16, 24, 6), (20, 28, 8)):
                    base = pos + 4 + u32(data, pos + ptr)
                    check(not n or pos + 120 <= base < base + n * step <= end, 'World material span')
                    counts.update(data[base+delta:base+n*step:step])
                pos = end
            check(pos and not any(data[pos:]), 'World collision padding')
    return counts


def verify(title, host):
    from tools.Assets.vehicle_rw import children, chunks, Rig, wheel_layout
    from tools.Installer.models import archive_members
    root = host / 'update' / ('gta' + title.lower())
    data = game_data(root, title)
    lines = (root / 'data/gta.dat').read_text('ascii').splitlines()
    image, = [host / s[4:] for s in lines if s.startswith('IMG UPDATE') and s.endswith('\\GTA3.IMG')]
    world, = [host / s[4:] for s in lines if s.startswith('IMG UPDATE') and s.endswith('\\WORLD.IMG')]
    materials = world_materials(world)
    source = world_materials(root / 'models/world.img')
    mapped = {24: 6, 26: 25, 89: 4, 35: 18, 44: 70, 12: 34, 30: 33}
    expected = Counter()
    for material, n in source.items():
        expected[mapped.get(material, material)] += n
    check(materials == expected and materials[6] and not materials[24], 'World surface conversion')
    print(title, 'gravel', materials[6], 'pavement', materials[4])
    members = archive_members(image)
    lcs = title == 'LCS'
    if lcs:
        default, = [host / s.split()[-1] for s in lines if s.startswith('#STORIES DEFAULT ')]
        ide, = [host / s[4:] for s in default.read_text().splitlines()
                if s.startswith('IDE UPDATE') and s.endswith('\\VEHICLES.IDE')]
        rows = {a[1]: a for line in ide.read_text().splitlines() if len(a := line.replace(',', ' ').split()) > 3}
    ids = range(130, 217) if lcs else range(170, 281)
    models = {i: u32(data, u32(data, 60) + i*4) for i in ids}
    counts = Counter()
    for i, model in models.items():
        name = ('lsv' if lcs else 'vs') + str(i)
        raw = members[name+'.dff']
        body = raw[:12 + u32(raw, 4)]
        extension = list(chunks(body, 12, len(body)))[-1]
        col, = [body[s:e] for k, s, e in children(body, extension) if k == 0x253f2fa]
        addr = u32(data, model + 20)
        if not addr and not lcs:
            match, = [p for p in models.values() if u32(data, p+20) and
                      data[p+84:p+344] == data[model+84:model+344] and
                      data[p+624:p+626] == data[model+624:model+626]]
            addr = u32(data, match + 20)
            counts['shared'] += 1
        if addr:
            verify_col(data, addr, col, lcs, counts)
            counts['verified'] += 1
        else:
            check(lcs and i == 198 and col[:4] == b'COL3' and struct.unpack_from('<H', col, 74)[0] == 5,
                  'Unexpected missing disc collision')
            counts['derived'] += 1
        if not lcs:
            continue
        rig = Rig(body)
        if rows[name][3] == 'heli':
            check({'moving_rotor', 'static_rotor'} <= set(rig.names), 'Rotor binding ' + name)
        if rows[name][3] != 'car':
            continue
        mesh, = [rig.geometry[g] for f, g, _ in rig.parts if rig.names[f] == 'wheel']
        start, n = wheel_layout(mesh)
        radius = max(math.hypot(y, z) for _, y, z in
                     struct.iter_unpack('<3f', mesh[start+24:start+24+12*n]))
        check(all(abs(float(s)*.5 - radius) < 1e-6 for s in rows[name][12:14]), 'Wheel fit ' + name)
        counts['tires'] += 1
    print(title, dict(counts))


if __name__ == '__main__':
    sys.path[:0] = [str(ROOT.parent / 'MTA-VCS/tools'), str(ROOT.parent / 'mta_map_tools')]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host', type=Path, default=ROOT / 'build/sandbox')
    host = parser.parse_args().host.resolve(strict=True)
    for game in ('LCS', 'VCS'):
        verify(game, host)
