"""Build a bounded SA streaming set from LCS exterior meshes and physical entities."""
from collections import Counter, defaultdict
import math
import struct

from tools.Assets.disc import check, u32
from tools.Installer.lcs_disc import LEVELS, fields
from tools.Installer.lcs_world import Level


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


def make_city(disc, objects, maps, ids, report):
    from renderware import dff, mesh_bounds
    from convert import pack_texture_dictionaries
    entities = defaultdict(list)
    for line in (maps/'entities.tsv').read_text().splitlines()[1:]:
        pool, slot, model, region, area, *values = line.split()
        if int(model) in objects and int(area) == 0:
            entities[max(1, int(region))].append((int(model), list(map(float, values))))
    definitions, instances, members, collision = [], [], [], bytearray()
    for number, region in enumerate(LEVELS, 1):
        report('Packing SA streaming cells for '+region)
        level = Level(disc, region)
        cells = {}
        for (slot, state, identity, rid, layer), (_, matrix, bounds, _) in level.instances.items():
            if slot >= 0 or layer == 0:
                continue
            x, y = (math.floor(v/64)*64+32 for v in matrix[12:14])
            center = (x, y, 0)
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
        for center, cell in sorted(cells.items()):
            written = False
            def parts():
                yield from geometries(cell, level, rasters)
                if not written and cell.sources:
                    cell.sources.clear()
                    yield from geometries(cell, level, rasters)
            for pos, uv, colors, faces, textures, needed in parts():
                slot = next(ids)
                key = f'lcb{slot}'
                bounds = mesh_bounds(pos)
                members.append((key+'.dff', dff(key, pos, uv, colors, faces, textures, bounds=bounds)))
                collision.extend((Cell(center) if written else cell).collision(key, bounds))
                written = True
                info = dict(name=key, id=slot)
                batches.append((info, needed))
                instances.append(f'{slot}, {key}, 0, {center[0]}, {center[1]}, {center[2]}, 0, 0, 0, 1, -1')
            check(written or not (cell.triangles or cell.spheres), 'Empty LCS collision cell')
        members.extend(sorted(pack_texture_dictionaries({'lcb'+region: batches}).items()))
        definitions.extend(f"{i['id']}, {i['name']}, {i['txd']}, 330, 0" for i, _ in batches)
        del level
    check(0 < len(instances) < 12000, 'LCS building pool capacity')
    return definitions, instances, members, collision


def runtime(disc, work, out, report):
    """Publish streamable exterior cells separately from the lossless source indexes."""
    import csv
    from renderware import img
    maps = work/'world/data/maps'
    objects = static_collisions(disc, maps)
    definitions, instances, members, collision = make_city(disc, objects, maps, iter(range(19999, 9999, -1)), report)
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
    # SA requests these sectors even when navigation is backed by a separate path graph.
    members.extend((f'nodes{i}.dat', bytes(20)) for i in range(64))
    members.append(('lcworld.col', bytes(collision)))
    check(len(set(name for name, _ in members)) == len(members), 'Duplicate LCS streaming member')
    (out/'models').mkdir()
    img(out/'models/lcworld.img', sorted(members))
    target = out/'data/maps'
    target.mkdir(parents=True)
    (target/'lcworld.ide').write_text('\n'.join(['objs', *definitions, 'end', '']), 'ascii')
    lines = [r'IMG UPDATE\GTALCS\MODELS\GTA3.IMG', r'IMG UPDATE\GTALCS\MODELS\LCWORLD.IMG',
             r'IMG UPDATE\GTALCS\MODELS\RADAR.IMG', r'IDE UPDATE\GTALCS\DATA\MAPS\LCWORLD.IDE']
    for i in range(0, len(instances), 1000):
        filename = f'lc{i//1000}.ipl'
        lines.append('IPL UPDATE\\GTALCS\\DATA\\MAPS\\' + filename.upper())
        (target/filename).write_text('\n'.join(['inst', *instances[i:i+1000], 'end', '']), 'ascii')
    (out/'data/lcworld.dat').write_text('\n'.join(lines + ['']), 'ascii')

