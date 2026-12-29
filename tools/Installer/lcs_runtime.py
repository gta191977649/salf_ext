"""Build a bounded SA streaming set from LCS exterior meshes and physical entities."""
from collections import Counter, defaultdict
import math
import struct
import zlib

from tools.Assets.disc import check, u32
from tools.Installer.lcs_disc import LEVELS, fields
from tools.Installer.lcs_world import Level, placement


def local(point, matrix, center):
    x, y, z = point
    return tuple(x*matrix[i] + y*matrix[i+4] + z*matrix[i+8] + matrix[i+12]-center[i] for i in range(3))


def static_collisions(disc, maps):
    from modeldata import serialize_collision
    data = (maps/'city.col').read_bytes()
    models = {}
    for row in (maps/'collisions.tsv').read_text().splitlines()[1:]:
        _, slot, start, size = map(int, row.split())
        models[slot] = data[start:start+size]
    # CColModel has the same layout in the resident and streamed LCS banks.
    raw = bytearray(disc.game)
    surfaces = Counter()
    for slot, model in enumerate(disc.models):
        if not model or raw[model+16] not in (1, 3, 4):
            continue
        at = u32(raw, model+20)
        if not at:
            continue
        spheres, boxes, tris = fields(raw, at+48, '3H')
        if not (spheres or boxes or tris):
            continue
        original = raw[at+48:at+84]
        struct.pack_into('<3H', raw, at+48, boxes, tris, spheres)
        raw[at+56:at+80] = original[12:]
        models[slot] = serialize_collision(f'lcm{slot}', raw, at, surfaces)
        raw[at+48:at+84] = original
    return models


# CFileLoader::LoadScene classifies placements over 300 as distant
# buildings and clears collision. The SA view distance slider reaches 1.8.
PHYSICAL_DRAW_DISTANCE = int(300 / 1.8)


class Cell:
    """Bake a group of original matrices into one SA placement without changing world coordinates."""
    def __init__(self, center):
        self.center = center
        self.sources = []
        self.spheres = []
        self.triangles = []
        self.vertices = {}

    def add(self, data, matrix):
        sphere_count, box_count, triangle_count = fields(data, 72, '3H')
        spheres, boxes, _, points, faces = fields(data, 84, '5I')

        def vertex(point):
            xyz = tuple(round(x*128) for x in local(point, matrix, self.center))
            check(all(-32768 <= x < 32768 for x in xyz), 'LCS collision outside quantized cell')
            return self.vertices.setdefault(xyz, len(self.vertices))

        for i in range(sphere_count):
            x, y, z, radius, material, piece = fields(data, 4+spheres+i*20, '4fBB')
            self.spheres.append((*local((x, y, z), matrix, self.center), radius, material, piece))
        for i in range(box_count):
            *box, material, _ = fields(data, 4+boxes+i*28, '6fBB')
            # A rotated source box cannot remain axis aligned after batching.
            corners = [vertex([box[j+3*((mask>>j)&1)] for j in range(3)]) for mask in range(8)]
            for a, b, c, d in ((0, 2, 3, 1), (4, 5, 7, 6), (0, 1, 5, 4),
                               (2, 6, 7, 3), (0, 4, 6, 2), (1, 3, 7, 5)):
                self.triangles.extend([(corners[a], corners[b], corners[c], material),
                                       (corners[a], corners[c], corners[d], material)])
        remap = {}
        for i in range(triangle_count):
            a, b, c, surface = fields(data, 4+faces+i*8, '3HB')
            for index in (a, b, c):
                if index not in remap:
                    pos = fields(data, 4+points+index*6, '3h')
                    remap[index] = vertex(tuple(v/128 for v in pos))
            self.triangles.append((remap[a], remap[b], remap[c], surface))

    def parts(self):
        # SA ProcessColModels transforms every sphere into a fixed buffer
        # before testing bounds. It also caps the triangle candidate list.
        if len(self.spheres) <= 128 and len(self.triangles) <= 600:
            yield self
            return
        vertices = list(self.vertices)
        for i in range(max((len(self.spheres)+127)//128, (len(self.triangles)+599)//600)):
            part = Cell(self.center)
            if not i:
                part.sources = self.sources
            part.spheres = self.spheres[i*128:(i+1)*128]
            for a, b, c, material in self.triangles[i*600:(i+1)*600]:
                face = tuple(part.vertices.setdefault(vertices[index], len(part.vertices)) for index in (a, b, c))
                part.triangles.append((*face, material))
            yield part

    def collision(self, key, bounds):
        from modeldata import fit_collision_bounds
        check(max(len(self.spheres), len(self.triangles), len(self.vertices)) < 65536, 'LCS cell too large')
        spheres = b''.join(struct.pack('<4f4B', *s, 0, 0x6f) for s in self.spheres)
        points = b''.join(struct.pack('<3h', *p) for p in self.vertices)
        points += bytes(-len(points) % 4)
        faces = b''.join(struct.pack('<3H2B', *f, 0x6f) for f in self.triangles)
        low, high, sphere = bounds
        body = struct.pack('<10f3HBB10I', *low, *high, *sphere, len(self.spheres), 0, len(self.triangles),
                           0, 0, 2 if spheres or faces else 0, 116 if spheres else 0, 0, 0,
                           116+len(spheres) if faces else 0, 116+len(spheres)+len(points) if faces else 0,
                           0, 0, 0, 0)
        body += spheres + points + faces
        return fit_collision_bounds(struct.pack('<4sI22sH', b'COL3', len(body)+24, key.encode(), 0)+body, bounds)


def geometries(cell, level, rasters):
    from renderware import txd_texture
    positions, uv, colors, faces, materials, textures = [], [], [], [], {}, {}
    for rid, matrix in cell.sources:
        for tid, (xyz, coords, rgba) in level.mesh(rid):
            if positions and (len(positions)+len(xyz) > 20000 or (tid not in materials and len(materials) >= 48)):
                if faces:
                    yield positions, uv, colors, faces, list(materials.values()), textures
                positions, uv, colors, faces, materials, textures = [], [], [], [], {}, {}
            if tid not in rasters:
                levels = level.raster(tid)
                key = 'lc'+level.region[:3]+str(tid)
                rasters[tid] = key, txd_texture(key, levels), 6 if len(levels) > 1 else 2
            key, native, filtering = rasters[tid]
            textures[key] = native
            materials[tid] = key, filtering
            mat = list(materials).index(tid)
            start = len(positions)
            positions.extend(local(p, matrix, cell.center) for p in xyz)
            uv.extend(coords)
            colors.extend(rgba)
            for i in range(len(xyz)-2):
                a, b, c = start+i, start+i+1, start+i+2
                if i & 1:
                    b, c = c, b
                if positions[a] != positions[b] and positions[b] != positions[c] and positions[c] != positions[a]:
                    faces.append((a, b, c, mat))
    if faces:
        yield positions, uv, colors, faces, list(materials.values()), textures
    if not cell.sources and cell.triangles:
        # A detached offshore collision sector has no render pass. Use the original
        # contact surface as a transparent carrier so SA streams its COL independently.
        yield ([tuple(v/128 for v in point) for point in cell.vertices],
               [(0, 0)]*len(cell.vertices), [(0, 0, 0, 0)]*len(cell.vertices),
               [(a, b, c, 0) for a, b, c, _ in cell.triangles], [('', 2)], {})
    elif not cell.sources and cell.spheres:
        x, y, z, r, *_ = cell.spheres[0]
        yield ([(x-r, y, z), (x+r, y, z), (x, y, z+r)], [(0, 0)]*3, [(0, 0, 0, 0)]*3,
               [(0, 1, 2, 0)], [('', 2)], {})


def swap_groups(level):
    """The LVZ maps instance IDs to swaps. IMG child sectors supply state-dependent resources."""
    count, table = fields(level.data, 0x320, 'II')
    by_instance = {}
    for i in range(count):
        group, state, identity = fields(level.data, table + 4*i, 'BBH')
        if group < 128:
            by_instance[identity] = group, state
    by_resource = defaultdict(set)
    for _, group, state, child in level.swap_rows:
        if group >= 128:
            continue
        offset, size = level.sectors[child]
        table, count = fields(level.archive, offset, 'IH')
        check(table + count*8 <= size, 'Invalid swap sector')
        for i in range(count):
            rid, address = fields(level.archive, offset - 32 + table + i*8, 'II')
            if address:
                by_resource[rid].add((group, state))
    groups = {}
    for _, _, identity, rid, _ in level.instances:
        if identity in by_instance:
            groups[identity, rid] = by_instance[identity]
            continue
        choices = set(by_resource.get(rid, ()))
        raw, p, _, end = level.resource(rid)
        count = fields(raw, p, 'H')[0]
        check(count <= 2048 and p + 4 + count*22 <= end, 'Invalid swap geometry')
        for i in range(count):
            material = fields(raw, p+4+i*22, 'H')[0]
            choices.update(by_resource.get(material, ()))
        if len(choices) == 1:
            groups[identity, rid] = next(iter(choices))
    return groups


def script_buildings(disc):
    payload = disc.script[8:]
    table = u32(payload, 3)
    names = table + 12 + u32(payload, table+8)*2
    count = u32(payload, names)
    check(names + 4 + 24*count == u32(payload, table+3), 'Invalid LCS model name table')
    keys = {zlib.crc32(payload[names+4+24*i:names+28+24*i].split(b'\0')[0].upper()) ^ 0xffffffff
            for i in range(1, count)}
    return {slot: u32(disc.game, ptr+8) for slot, ptr in enumerate(disc.models)
            if ptr and disc.game[ptr+16] in (1, 3) and u32(disc.game, ptr+8) in keys}


def make_city(disc, objects, maps, ids, report):
    from renderware import dff, mesh_bounds
    from convert import pack_texture_dictionaries
    entities = defaultdict(list)
    definitions, instances, members, collision, bindings = [], [], [], bytearray(), []
    # Render meshes are independent of the physical PS2 building pool. Preserve individual
    # physical instances for model replacements instead of merging them into permanent cells.
    buildings = script_buildings(disc)
    for slot, model_key in buildings.items():
        model = 10000 + slot
        key = f'lcp{slot}'
        col = objects.get(slot)
        if col:
            low, high = fields(col, 32, '3f'), fields(col, 44, '3f')
            sphere = fields(col, 56, '4f')
            collision.extend(col[:8] + struct.pack('<22s', key.encode()) + col[30:])
        else:
            low = high = (0., 0., 0.)
            sphere = (0., 0., 0., 0.01)
            collision.extend(struct.pack('<4sI22sH10f48x', b'COL3', 112, key.encode(), 0, *low, *high, *sphere))
        points = [low, (high[0], high[1], low[2]), high]
        members.append((key+'.dff', dff(key, points, [(0, 0)]*3, [(0, 0, 0, 0)]*3, [(0, 1, 2, 0)],
                                         [('', 2)], bounds=(low, high, sphere))))
        definitions.append(f'{model}, {key}, generic, {PHYSICAL_DRAW_DISTANCE}, 0')
        bindings.append(f'building {slot} {model_key:08x} {model}')
    for line in (maps/'entities.tsv').read_text().splitlines()[1:]:
        pool, slot, model, region, area, *values = line.split()
        if int(model) in buildings and int(pool) in (0, 1) and int(area) == 0:
            matrix = list(map(float, values))
            _, quat = placement(matrix)
            coords = ', '.join(map(str, (*matrix[12:15], *quat)))
            instances.append(f'{10000+int(model)}, lcp{model}, 0, {coords}, -1')
            continue
        if int(model) in objects and int(area) == 0:
            entities[max(1, int(region))].append((int(model), list(map(float, values))))
    check(len(definitions) == len(buildings) and instances and len(members) == len(buildings),
          'Missing physical building entries')
    for number, region in enumerate(LEVELS, 1):
        report('Packing SA streaming cells for '+region)
        level = Level(disc, region)
        cells = {}
        conditional = {}
        groups = swap_groups(level)
        for (slot, state, identity, rid, layer), (_, matrix, bounds, _) in level.instances.items():
            # An overlay contains copies of the base sector. Stream only
            # its new resources and let the script switch their visibility.
            if layer == 0 or (slot >= 0 and (-1, -1, identity, rid, layer) in level.instances):
                continue
            x, y = (math.floor(v/64)*64+32 for v in matrix[12:14])
            center = (x, y, 0)
            group = (slot, state) if slot >= 0 else groups.get((identity, rid))
            if group:
                conditional.setdefault((group, center), Cell(center)).sources.append((rid, matrix))
            else:
                cells.setdefault(center, Cell(center)).sources.append((rid, matrix))
        for model, m in entities[number]:
            x, y = (math.floor(v/64)*64+32 for v in m[12:14])
            key = (x, y, 0)
            col = objects[model]
            if key not in cells:
                near = min(cells, key=lambda p: math.dist(p, key))
                if math.dist(key, near) <= 100:
                    key = near
            if fields(col, 68, 'f')[0] > 180:
                key = tuple(m[12:15])
            cells.setdefault(key, Cell(key)).add(col, m)
        batches = []
        rasters = {}
        units = [((0, 0), cell) for _, cell in sorted(cells.items())]
        units.extend((group, cell) for (group, _), cell in sorted(conditional.items()))
        for (group, state), cell in ((binding, part) for binding, unit in units for part in unit.parts()):
            center = cell.center
            written = False
            def parts():
                yield from geometries(cell, level, rasters)
                if not written and cell.sources:
                    cell.sources.clear()
                    yield from geometries(cell, level, rasters)
            for pos, uv, colors, faces, textures, needed in parts():
                slot = next(ids)
                check(slot >= 15000, 'LCS streaming ID overlap')
                if group:
                    bindings.append(f'swap {group} {state} {slot}')
                key = f'lcb{slot}'
                bounds = mesh_bounds(pos)
                members.append((key+'.dff', dff(key, pos, uv, colors, faces, textures, bounds=bounds)))
                collision.extend((Cell(center) if written else cell).collision(key, bounds))
                physical = not written and (cell.triangles or cell.spheres)
                info = dict(name=key, id=slot, distance=PHYSICAL_DRAW_DISTANCE if physical else 330)
                written = True
                batches.append((info, needed))
                # SA area 13 follows visible script swaps across interior transitions.
                area = 13 if group else 0
                instances.append(f'{slot}, {key}, {area}, {center[0]}, {center[1]}, {center[2]}, 0, 0, 0, 1, -1')
            check(written or not (cell.triangles or cell.spheres), 'Empty LCS collision cell')
        members.extend(sorted(pack_texture_dictionaries({'lcb'+region: batches}).items()))
        definitions.extend(f"{i['id']}, {i['name']}, {i['txd']}, {i['distance']}, 0" for i, _ in batches)
        del level
    check(0 < len(instances) < 12000, 'LCS building pool capacity')
    defined = {row.split(',')[0] for row in definitions}
    placed = {row.split(',')[0] for row in instances}
    check(len(defined) == len(definitions) and placed <= defined, 'Invalid LCS world definitions')
    for binding in bindings:
        kind, _, _, model = binding.split()
        check(model in defined and (kind != 'swap' or model in placed), 'Unbound LCS building')
    return definitions, instances, members, collision, bindings


def model_bounds(data, key):
    """Represent PS2 objects without collision volumes by their actual RW render bounds."""
    from vcs_model_assets import chunks
    from renderware import mesh_bounds
    points = []
    for kind, begin, end in chunks(data, 12, 12 + u32(data, 4)):
        if kind != 26:
            continue
        for tag, start, stop in chunks(data, begin, end):
            if tag != 15:
                continue
            _, geo, limit = next(chunks(data, start, stop))
            flags, triangles, vertices, morphs = fields(data, geo, '4I')
            uv = (flags >> 16) & 255 or (2 if flags & 128 else int(bool(flags & 4)))
            offset = geo + 16 + vertices * (4 * bool(flags & 8) + 8 * uv) + 8 * triangles
            check(morphs and offset + 16 <= limit, 'Missing LCS model bounds ' + key)
            x, y, z, r = fields(data, offset, '4f')
            check(r >= 0 and math.isfinite(r), 'Invalid LCS model bounds ' + key)
            points.extend((x+i*r, y+j*r, z+k*r) for i in (-1, 1) for j in (-1, 1) for k in (-1, 1))
    check(points, 'No LCS model geometry ' + key)
    low, high, sphere = mesh_bounds(points)
    return struct.pack('<4sI22sH10f48x', b'COL3', 112, key.encode(), 0, *low, *high, *sphere)


def runtime(disc, work, out, report):
    """Publish streamable exterior cells separately from the lossless source indexes."""
    import csv
    from tools.Installer.models import archive_members
    from renderware import img
    maps = work/'world/data/maps'
    objects = static_collisions(disc, maps)
    models = archive_members(work/'models/models/gta3.img')
    definitions, instances, members, collision, bindings = make_city(
        disc, objects, maps, iter(range(19999, 14999, -1)), report)
    with (work/'models/.install/roster.tsv').open(encoding='ascii') as source:
        for row in csv.DictReader(source, delimiter='\t'):
            if row['type'] != 'mdl' or row['class'] not in ('object', 'weapon'):
                continue
            slot = int(row['slot'])
            tx = int(row['textureSlot'])
            check(0 <= slot < 5000 and tx >= 0, 'LCS model outside streaming range')
            definitions.append(f'{5000+slot}, lcm{slot}, lct{tx}, 180, 0')
            if slot in objects:
                col = objects[slot]
                collision.extend(col[:8] + struct.pack('<22s', f'lcm{slot}'.encode()) + col[30:])
            else:
                collision.extend(model_bounds(models[row['member']], f'lcm{slot}'))
    # SA requests these sectors even when navigation is backed by a separate path graph.
    members.extend((f'nodes{i}.dat', bytes(20)) for i in range(64))
    members.append(('lcworld.col', bytes(collision)))
    check(len(set(name for name, _ in members)) == len(members), 'Duplicate LCS streaming member')
    (out/'models').mkdir()
    img(out/'models/lcworld.img', sorted(members))
    target = out/'data/maps'
    target.mkdir(parents=True)
    # The PS2 ferry instance references a circular path and nine speed intervals.
    game = disc.game
    route = u32(game, u32(game, 200))
    length, duration, count, nodes, lines = fields(game, route, 'ffh2xII')
    check(1 < count < 1024 and length > 0 and duration > 0, 'Invalid ferry route')
    points = [fields(game, nodes+16*i, '4f') for i in range(count)]
    curves = [fields(game, lines+20*i+4, '4f') for i in range(9)]
    check(fields(game, lines+184, 'f')[0] == duration, 'Incomplete ferry speed table')
    (target/'ferry.dat').write_text('\n'.join(' '.join(map(str, row)) for row in
        [(length, duration, count, len(curves)), *points, *curves])+'\n', 'ascii')
    (target/'bindings.tsv').write_text('\n'.join(bindings)+'\n', 'ascii')
    (target/'lcworld.ide').write_text('\n'.join(['objs', *definitions, 'end', '']), 'ascii')
    lines = [r'IMG UPDATE\GTALCS\MODELS\GTA3.IMG', r'IMG UPDATE\GTALCS\MODELS\LCWORLD.IMG',
             r'IMG UPDATE\GTALCS\MODELS\RADAR.IMG', r'IDE UPDATE\GTALCS\DATA\MAPS\LCWORLD.IDE']
    for i in range(0, len(instances), 1000):
        filename = f'lc{i//1000}.ipl'
        lines.append('IPL UPDATE\\GTALCS\\DATA\\MAPS\\' + filename.upper())
        (target/filename).write_text('\n'.join(['inst', *instances[i:i+1000], 'end', '']), 'ascii')
    (out/'data/lcworld.dat').write_text('\n'.join(lines + ['']), 'ascii')



def host_files(host, work, out):
    """Mount a separate SA level with a private bootstrap, leaving all profile packs intact."""
    import csv
    import re
    from renderware import img
    from tools.Installer.lcs_skin import adapt_pedestrian
    from tools.Installer.models import archive_members
    from tools.Build import mission_pack
    data = out/'data'
    data.mkdir()
    private = out/'.install/host'
    private.mkdir(parents=True)
    omit = set()
    retained = []
    for line in (host/'data/gta.dat').read_text('latin1').splitlines():
        if not line.startswith('IDE '):
            continue
        path = host/line[4:].strip()
        check(path.resolve().is_relative_to(host.resolve()), 'Invalid host IDE')
        if path.parent.name.lower() in mission_pack.OMITTED_MAP_DIRS:
            omit.update(name.lower()+b'.dff' for name in re.findall(rb'(?m)^\s*\d+\s*,\s*([^,\s]+)', path.read_bytes()))
        else:
            retained.append(line)
    for name in ('gta3', 'gta_int'):
        mission_pack.stream_index(host/'models'/(name+'.img'), private/(name+'.dir'), omit)
    defaults = (host/'data/default.dat').read_bytes()
    check(defaults.count(b'DATA\\PEDS.IDE') == 1, 'Unsupported host default.dat')
    (data/'default.dat').write_bytes(defaults.replace(b'DATA\\PEDS.IDE', b'UPDATE\\GTALCS\\DATA\\PEDS.IDE'))
    peds = (host/'data/peds.ide').read_bytes()
    models = archive_members(work/'models/models/gta3.img', trim=True)
    from vcs_model_assets import chunks
    players, bindings, characters = [], [], []
    host_slots = iter(sorted({int(key) for key in re.findall(rb'(?m)^(\d+),', peds)
                              if 25 <= int(key) < 265}))
    seen = set()
    with (work/'models/.install/roster.tsv').open(encoding='ascii') as table:
        for row in csv.DictReader(table, delimiter='\t'):
            name = row['name'].lower()
            if row['type'] == 'extra':
                # Gameplay skins have a clump root and 24 HAnim nodes. The
                # higher detail cinematic cast stays in the original archive.
                raw = models[row['member']]
                _, at, end = next(c for c in chunks(raw, 12, len(raw)) if c[0] == 14)
                if u32(raw, at+12) != 25 or name in seen:
                    continue
                skin, _ = adapt_pedestrian(raw)
                seen.add(name)
                if re.fullmatch(r'plr[0-9]*', name):
                    slot = 8 + int(name[3:] or 1)
                    bindings.append(f'{name} {slot}')
                else:
                    slot = next(host_slots)
                    characters.append(f'extra {name.upper()} {slot}')
            elif row['type'] == 'mdl' and row['class'] == 'ped':
                # The model stage has already expanded these skeletons.
                skin = models[row['member']]
                slot = next(host_slots)
                characters.append(f"ped {row['slot']} {slot}")
            else:
                continue
            key = 'lc'+name if slot <= 24 else 'lcp'+str(slot)
            players.append((key+'.dff', skin))
            player = (f"{slot}, {key}, lct{row['textureSlot']}, CIVMALE, STAT_SENSIBLE_GUY, man, 0, 0, "
                      "man, 1,4, PED_TYPE_GEN, VOICE_GEN_MALE01, VOICE_GEN_MALE01")
            peds, count = re.subn(rb'(?m)^'+str(slot).encode()+rb',[^\r\n]*', player.encode(), peds)
            check(count == 1, 'Unsupported host ped slot')
    check(len(bindings) == 16 and len(characters) == 150, 'Incomplete pedestrian set')
    (out/'models').mkdir()
    img(out/'models/lcplayer.img', sorted(players))
    (data/'outfits.tsv').write_text('\n'.join(bindings)+'\n', 'ascii')
    (data/'pedmodels.tsv').write_text('\n'.join(characters)+'\n', 'ascii')
    (data/'peds.ide').write_bytes(peds)
    world = (work/'runtime9/data/lcworld.dat').read_text('ascii').splitlines()
    lines = [line for line in world if line.startswith('IMG ')]
    lines.append(r'IMG UPDATE\GTALCS\MODELS\LCPLAYER.IMG')
    lines += [r'IMG DATA\PATHS\CARREC.IMG', r'IMG MODELS\CUTSCENE.IMG', 'SPLASH loadsc2']
    lines += [line for line in world if line.startswith('IDE ')] + retained
    lines += ['SPLASH loadsc2'] + [line for line in world if line.startswith('IPL ')] + ['SPLASH loadsc4']
    (data/'gta_lcs.dat').write_text('\n'.join(lines)+'\n', 'ascii')
    (private/'scr.scm').write_bytes(mission_pack.bootstrap(b'LCSBOOT', b'LCS5'))
    (private/'text.gxt').write_bytes(mission_pack.pack_text('Liberty City Stories'))

