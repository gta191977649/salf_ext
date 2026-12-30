"""Attach SLUS-21423 light effects to the generated SA streaming geometry."""
from collections import defaultdict
import math
import struct

from tools.Assets.disc import check, u32
from tools.Assets.distant_lights import chunks
from tools.Assets.ide import TWO_SIDED
from tools.Installer.lcs_disc import fields, name
from tools.Installer.lcs_runtime import local, PHYSICAL_DRAW_DISTANCE
from tools.Installer.model_names import game_data


def model_lights(data):
    # CBaseModelInfo + 0x11 / + 0x18 and the 64-byte effect array in 0x259DC8.
    count, table = fields(data, 84, 'II')
    models, pointers = fields(data, 56, 'II')
    check(count and table + 64 * count <= len(data), 'Invalid LCS effect array')
    result = defaultdict(list)
    for model, ptr in enumerate(fields(data, pointers, f'{models}I')):
        if not ptr:
            continue
        size, start = fields(data, ptr + 17, 'B6xh')
        check(not size or 0 <= start <= count - size, 'Invalid LCS model effects')
        for index in range(start, start + size):
            record = table + index * 64
            if data[record + 20] != 0:
                continue
            pos = fields(data, record, '3f')
            rgba = fields(data, record + 16, '4B')
            sizes = fields(data, record + 24, '4f')
            mode, wet, flare, strength, flags = fields(data, record + 40, '5B')
            textures = [name(data[p+16:p+48]).encode('ascii') for p in fields(data, record + 48, 'II')]
            check(all(math.isfinite(v) for v in (*pos, *sizes)) and
                  all(0 < len(t) < 24 for t in textures), 'Invalid LCS light')
            # LCS pairs each cadence with a night-only variant. SA stores
            # visibility in separate bits and reserves mode 7 for traffic lights.
            flash = (0, 0, 1, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 8, 9)
            check(mode < len(flash) and flags < 8, 'Unknown LCS light behaviour')
            flags |= 0x40 if mode in (1, 3, 5, 7, 9, 11) else 0x60
            payload = struct.pack('<4B4f5B24s24s3x', *rgba, *sizes, flash[mode], wet, flare, strength,
                                  flags, *textures)
            result[model].append((pos, payload))
    return result


def attachments(root):
    lights = model_lights(game_data(root, 'LCS'))
    maps = root / 'data/maps'
    # Use only persistent exterior cells, never a timed, swap or distant pass.
    physical = set()
    for row in (maps / 'lcworld.ide').read_text('ascii').splitlines():
        a = row.split(', ')
        if len(a) == 5 and a[1].startswith('lcb') and int(a[3]) == PHYSICAL_DRAW_DISTANCE and int(a[4]) in (0, TWO_SIDED):
            physical.add(a[1])
    cells = {}
    # A repaired install may retain unused pages from an older world.
    for line in (root / 'data/lcworld.dat').read_text('ascii').splitlines():
        if not line.startswith('IPL '):
            continue
        path = maps / line.rsplit('\\', 1)[-1].lower()
        for row in path.read_text('ascii').splitlines():
            a = row.split(', ')
            if len(a) == 11 and a[1] in physical and a[2] == '0' and a[-1] == '-1':
                cells.setdefault(tuple(map(float, a[3:6])), a[1])
    check(cells, 'Missing LCS light placement cells')
    buildings = {int(r.split()[1]) for r in (maps / 'bindings.tsv').read_text('ascii').splitlines()
                 if r.startswith('building ')}
    result = defaultdict(list)
    placed = 0
    for row in (maps / 'entities.tsv').read_text('ascii').splitlines()[1:]:
        pool, _, model, _, area, *values = row.split()
        model = int(model)
        if int(area) or model not in lights:
            continue
        placed += len(lights[model])
        if pool == '2' or model in buildings:
            # Keep movable lights local so a fallen or removed lamp takes
            # its glow, point light and projection with it.
            prefix = 'lcm' if pool == '2' else 'lcp'
            result[f'{prefix}{model}.dff'] = lights[model]
            continue
        matrix = list(map(float, values))
        for pos, payload in lights[model]:
            world = local(pos, matrix, (0, 0, 0))
            center = min(cells, key=lambda c: math.dist(c[:2], world[:2]))
            result[cells[center] + '.dff'].append((local(pos, matrix, center), payload))
    print(f'LCS 2DFX lights: {sum(map(len, lights.values()))} definitions, {placed} exterior placements')
    return result


def attach(data, lights):
    """Extend the intact atomic only. Preserve other plugins and all damaged geometry."""
    end = 12 + u32(data, 4)
    check(u32(data, 0) == 16 and end <= len(data) and 0 < len(lights) <= 255, 'Invalid LCS light clump')
    parents = [(16, 12, end)]
    for tag in (26, 15, 3):
        children = chunks(data, *parents[-1][1:])
        part = next((c for c in children if c[0] == tag), None)
        check(part, 'Missing LCS geometry extension')
        parents.append(part)
    plugin = 0x253f2f8
    _, begin, stop = parents[-1]
    check(all(t != plugin for t, _, _ in chunks(data, begin, stop)), 'Duplicate 2DFX plugin')
    body = struct.pack('<I', len(lights)) + b''.join(
        struct.pack('<3fII', *pos, 0, len(payload)) + payload for pos, payload in lights)
    extra = struct.pack('<III', plugin, len(body), u32(data, begin - 4)) + body
    out = bytearray(data[:stop] + extra + data[stop:end])
    for _, start, finish in parents:
        struct.pack_into('<I', out, start - 8, finish - start + len(extra))
    return bytes(out)
