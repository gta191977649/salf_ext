"""Write the PC load lists, dedicated IMG directories and Baxter archive."""
import json
import re
import struct

import renderware
from tools.Assets.disc import check, u32
from tools.Assets.ide import definitions, TWO_SIDED
from tools.Build import mission_pack
from tools.Build.sandbox import OFFICE_MODELS, office_collision
from tools.Installer.models import archive_members


def assemble_base(ctx, office):
    data = ctx.out / 'data'
    source = json.loads((ctx.base / 'baxter.json').read_text())['models']
    members = archive_members(ctx.base / 'baxter.img')
    bounds = bytearray(office_collision((ctx.base / 'baxter.col').read_bytes()))
    for slot in OFFICE_MODELS:
        if slot < 100:
            continue
        key = f'office{slot}'
        source.append(dict(id=slot, name=key, txd=key, drawDistance=100, flags=TWO_SIDED, hours=None))
        # Scripted props require a streaming bound. Use the decoded RW bounding spheres.
        from vcs_model_assets import chunks
        mesh = office[key + '.dff']
        spheres = []
        for kind, begin, end in chunks(mesh, 12, 12 + u32(mesh, 4)):
            if kind != 26:
                continue
            for tag, start, stop in chunks(mesh, begin, end):
                if tag != 15:
                    continue
                _, geo, limit = next(chunks(mesh, start, stop))
                flags, triangles, vertices, morphs = struct.unpack_from('<IIII', mesh, geo)
                uv = (flags >> 16) & 255 or (2 if flags & 128 else int(bool(flags & 4)))
                offset = geo + 16 + vertices * (4 * bool(flags & 8) + 8 * uv) + 8 * triangles
                check(morphs and offset + 16 <= limit, 'Missing prop bounds ' + key)
                spheres.append(struct.unpack_from('<4f', mesh, offset))
        check(spheres, 'No prop geometry ' + key)
        radius = max((x*x + y*y + z*z)**.5 + r for x, y, z, r in spheres)
        check(0 < radius < 100, 'Invalid prop bounds ' + key)
        bounds += struct.pack('<4sI22sH10f48x', b'COL3', 112, key.encode(), 0,
                              *([-radius]*3 + [radius]*3), 0, 0, 0, radius)
    source.extend(json.loads((ctx.objects / 'definitions.json').read_text()))
    (data / 'maps/baxter.ide').write_text(definitions(source), 'ascii')
    objects = json.loads((ctx.objects / 'assets.json').read_text())
    rows = []
    for name, key, slot, textured in objects:
        rows.append(f'{name} {slot} {int(key[3:])}\n')
        bounds.extend((ctx.objects / (key + '.col')).read_bytes())
        for ext in (['.dff', '.txd'] if textured else ['.dff']):
            members[key + ext] = (ctx.objects / (key + ext)).read_bytes()
    (data / 'objects.tsv').write_text(''.join(rows), 'ascii')
    members['bxbase.col'] = bytes(bounds)
    members.update(office)
    members['vcposes.ifp'] = (ctx.base / 'vcposes.ifp').read_bytes()
    # SA requests 64 node sectors. The VCS road and pedestrian graphs have their own readers.
    for i in range(64):
        members[f'nodes{i}.dat'] = struct.pack('<5I', 0, 0, 0, 0, 0)
    path = ctx.out / 'models/baxter.img'
    renderware.img(path, sorted(members.items()))
    mission_pack.apply_surface_light(path)


def load_lists(ctx, omit):
    host, data = ctx.host, ctx.out / 'data'
    active = []
    for row in (host / 'data/gta.dat').read_text('latin1').splitlines():
        if not row.startswith('IDE '):
            continue
        path = host / row[4:].strip()
        check(path.resolve().is_relative_to(host), 'Unexpected host reference')
        if path.parent.name.lower() in mission_pack.OMITTED_MAP_DIRS:
            omit.update(name.lower() + b'.dff' for name in
                        re.findall(rb'(?m)^\s*\d+\s*,\s*([^,\s]+)', path.read_bytes()))
        else:
            active.append(row)
    for name in ('gta3', 'gta_int'):
        mission_pack.stream_index(host / 'models' / (name + '.img'),
                                  ctx.out / '.install/host' / (name + '.dir'), omit)
    default = (host / 'data/default.dat').read_bytes()
    for name in (b'PEDS.IDE', b'DEFAULT.IDE', b'VEHICLES.IDE'):
        default = default.replace(b'DATA\\' + name, b'UPDATE\\GTAVCS\\DATA\\' + name)
    (data / 'default.dat').write_bytes(default)
    info = json.loads((data / 'maps/index.json').read_text())
    for script in ('gta_vcs', 'story'):
        lines = [f'IMG UPDATE\\GTAVCS\\MODELS\\{key}.IMG' for key in ('GTA3', 'CITY', 'BAXTER', 'RADAR')]
        lines += [r'IMG DATA\PATHS\CARREC.IMG',
                  r'IMG UPDATE\GTAVCS\MODELS\STORY.IMG' if script == 'story' else r'IMG MODELS\CUTSCENE.IMG',
                  'SPLASH loadsc2', r'IDE UPDATE\GTAVCS\DATA\MAPS\BAXTER.IDE']
        if script == 'story':
            lines.append(r'IDE UPDATE\GTAVCS\DATA\MAPS\STORY.IDE')
        lines += [r'IDE UPDATE\GTAVCS\DATA\MAPS\CITY.IDE', *active, r'IPL UPDATE\GTAVCS\DATA\BAXTER.ZON',
                  'SPLASH loadsc2', *['IPL UPDATE\\GTAVCS\\DATA\\MAPS\\' + s.upper() for s in info['ipl']],
                  'SPLASH loadsc4']
        (data / (script + '.dat')).write_text('\n'.join(lines) + '\n', 'ascii')
    (data / 'baxter.zon').write_text('zone\nVCS, 3, -3000, -3000, -500, 3000, 3000, 500, 1, UNUSED\n'
                                    'BAXTER, 0, -3000, -3000, -500, 3000, 3000, 500, 1, BAXTER\nend\n', 'ascii')
    labels = dict(s.split('\t', 1) for s in ctx.labels.read_text('utf8').splitlines() if '\t' in s)
    lines = {}
    for key, label in re.findall(rb'\x0a([A-Z0-9_]{1,8})\0\x06\0.\x0a([A-Z0-9_]{1,8})\0',
                                 (ctx.data / 'main.scm').read_bytes(), re.S):
        key, label = key.decode(), label.decode()
        if label in labels and key not in labels and re.fullmatch(r'[A-Z0-9]+[0-9][A-Z]{2}', key):
            lines[key] = labels[label]
    check(lines, 'Missing original speech labels')
    (ctx.out / 'text/lines.tsv').write_text(''.join(f'{k}\t{v}\n' for k, v in sorted(lines.items())), 'utf8')
