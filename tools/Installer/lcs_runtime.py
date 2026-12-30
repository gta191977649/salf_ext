"""Build a bounded SA streaming set from LCS exterior meshes and physical entities."""
from collections import Counter, defaultdict
import hashlib
from itertools import groupby
import math
import struct
import zlib

from tools.Assets.disc import check, u32
from tools.Assets.ide import DRAW_LAST, TWO_SIDED, flags_for_sa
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

# SLUS-21423 sSector::passes, in streamworld.h order. The upper instance
# ID bit is not an SA culling flag. Leeds world geometry is two-sided.
ROAD, ADDITIVE, NO_Z_WRITE, DAMAGEABLE = 1, 8, 64, 0x1000
PASS_FLAGS = (0, 0, ROAD, 0, DRAW_LAST | NO_Z_WRITE, DRAW_LAST | ADDITIVE | NO_Z_WRITE, DRAW_LAST)


def model_flags(game, ptr, *, atomic=False):
    # LCS has no VCS extra model index. CSimpleModelInfo::m_flags is at 54.
    raw, = fields(game, ptr+54, 'H')
    flags = flags_for_sa(raw, {'disable_backface_culling'})
    if atomic and raw & 3:
        check((raw & 3) < game[ptr+52], 'Invalid LCS damage index')
        flags |= DAMAGEABLE
    return flags


def object_profile(game, ptr, flags, *, garage=False):
    index, = fields(game, ptr+26, 'h')
    if index == -1:
        return None
    table = u32(game, 116)
    check(index >= 0 and table >= 32, 'Invalid LCS object index')
    # LCS CObjectInfo is 32 bytes and lacks the final VCS explosion fields.
    props = fields(game, table + index*32, '7f3B')
    mass, turn, drag, bounce, buoy, uproot, mult, damage, response, camera = props
    check(all(math.isfinite(v) for v in props) and mass > 0 and turn > 0 and buoy > 0 and
          response <= 4 and camera <= 1, 'Invalid LCS physics')
    if garage:
        check(mass >= 99999 and not damage, 'Unexpected destructible LCS garage door')
        response, camera = 4, 1
    elif mass >= 99999 and not damage:
        return None  # Inert decorations must not consume the 2,500 SA dummies.
    # SA effect 1 needs a real damaged atomic. The LCS debris-specific effects
    # have no matching SA particle groups. Use native smash, never plugin 200.
    check(damage in (0, 1, 3, 20, 50, 60, 70, 80, 100), 'Unknown LCS damage effect')
    effect = 1 if damage == 1 and flags & DAMAGEABLE else 20 if damage else 0
    values = mass, turn, drag, bounce, .8*mass/buoy, uproot, mult, effect, response, camera
    return ' '.join(f'{v:.8g}' for v in values) + ' 0 0 0 0 0 none 100 0 0 0.1 0.07 0 1'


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
            return xyz

        def triangle(a, b, c, surface):
            # A flat box, or a narrow edge snapped to the COL3 grid, can
            # collapse to a line. SA normalizes its zero normal to +X and
            # may report contact anywhere on that plane inside the cell.
            x, y, z = (b[i] - a[i] for i in range(3))
            u, v, w = (c[i] - a[i] for i in range(3))
            if y*w == z*v and z*u == x*w and x*v == y*u:
                return
            indices = tuple(self.vertices.setdefault(p, len(self.vertices)) for p in (a, b, c))
            self.triangles.append((*indices, surface))

        for i in range(sphere_count):
            x, y, z, radius, material, piece = fields(data, 4+spheres+i*20, '4fBB')
            self.spheres.append((*local((x, y, z), matrix, self.center), radius, material, piece))
        for i in range(box_count):
            *box, material, _ = fields(data, 4+boxes+i*28, '6fBB')
            # A rotated source box cannot remain axis aligned after batching.
            corners = [vertex([box[j+3*((mask>>j)&1)] for j in range(3)]) for mask in range(8)]
            for a, b, c, d in ((0, 2, 3, 1), (4, 5, 7, 6), (0, 1, 5, 4),
                               (2, 6, 7, 3), (0, 4, 6, 2), (1, 3, 7, 5)):
                triangle(corners[a], corners[b], corners[c], material)
                triangle(corners[a], corners[c], corners[d], material)
        remap = {}
        for i in range(triangle_count):
            a, b, c, surface = fields(data, 4+faces+i*8, '3HB')
            for index in (a, b, c):
                if index not in remap:
                    pos = fields(data, 4+points+index*6, '3h')
                    remap[index] = vertex(tuple(v/128 for v in pos))
            triangle(remap[a], remap[b], remap[c], surface)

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


def pc_mipmaps(levels):
    """Preserve every authored level. SA allocates the entire D3D9 mip chain."""
    if len(levels) < 2:
        return levels
    from PIL import Image
    result = list(levels)
    while result[-1].size != (1, 1):
        size = tuple(max(1, side // 2) for side in result[-1].size)
        # Pillow resamples RGBA with premultiplied alpha. Transparent edges
        # must not inject their hidden colour into the last visible texels.
        result.append(result[-1].resize(size, Image.Resampling.BOX))
    return result


def geometries(cell, level, rasters):
    from renderware import txd_texture
    positions, uv, colors, faces, materials, textures = [], [], [], [], {}, {}
    for rid, matrix in cell.sources:
        for tid, k, (xyz, coords, rgba) in level.mesh(rid):
            if tid not in rasters:
                authored = level.raster(tid)
                levels = pc_mipmaps(authored)
                key = 'lc'+level.region[:3]+str(tid)
                raw, offset, _, _ = level.resource(tid)
                clamp = (u32(raw, offset+4) >> 18) & 3
                rasters[tid] = key, txd_texture(key, levels), len(authored)-1, clamp
            key, native, maximum, clamp = rasters[tid]
            # Keep the original vertex and texture budget per cell. SLUS-21423
            # 0x203270 sets TEX1.K per strip, even for a shared raster.
            if positions and (len(positions)+len(xyz) > 20000 or (key not in textures and len(textures) >= 48)):
                if faces:
                    yield positions, uv, colors, faces, list(materials), textures
                positions, uv, colors, faces, materials, textures = [], [], [], [], {}, {}
            textures[key] = native
            material = key, k, maximum, clamp
            mat = materials.setdefault(material, len(materials))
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
        yield positions, uv, colors, faces, list(materials), textures
    if not cell.sources and (cell.triangles or cell.spheres):
        yield [], [], [], [], [], {}


def physical_model(name, sphere):
    """A non-rendering atomic retains the model binding and 2DFX extension only."""
    from renderware import chunk, pack
    # No vertices, faces, materials or UVs. Collision is supplied solely by COL3.
    geometry = chunk(1, pack('4I4fII', 2, 0, 0, 1, *sphere, 0, 0))
    materials = chunk(8, chunk(1, pack('I', 0)))
    extensions = chunk(3, chunk(0x50E, pack('3I', 0, 0, 0)))
    identity = (1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0)
    frame = chunk(14, chunk(1, pack('I12fiI', 1, *identity, -1, 0)) +
                  chunk(3, chunk(0x253F2FE, name.encode('ascii'))))
    geometries = chunk(26, chunk(1, pack('I', 1)) + chunk(15, geometry + materials + extensions))
    atomic = chunk(20, chunk(1, pack('4I', 0, 0, 1, 0)) + chunk(3))
    return chunk(16, chunk(1, pack('III', 1, 0, 0)) + frame + geometries + atomic + chunk(3))


def collision_bounds(cell):
    from renderware import mesh_bounds
    points = [tuple(v/128 for v in point) for point in cell.vertices]
    for x, y, z, r, *_ in cell.spheres:
        points.extend(((x-r, y-r, z-r), (x+r, y+r, z+r)))
    return mesh_bounds(points)


def swap_groups(level):
    """The LVZ maps instance IDs to swaps. IMG child sectors supply state-dependent resources."""
    count, table = fields(level.data, 0x320, 'II')
    by_instance = {}
    timed = {}
    for i in range(count):
        group, state, identity = fields(level.data, table + 4*i, 'BBH')
        if group < 128:
            by_instance[identity] = group, state
        elif group != 255:
            check(state <= 24 and (group & 127) <= 24, 'Invalid LCS time window')
            timed[identity] = state, group & 127
    by_resource = defaultdict(set)
    hours_by_resource = defaultdict(set)
    for _, group, state, child in level.swap_rows:
        offset, size = level.sectors[child]
        table, count = fields(level.archive, offset, 'IH')
        check(table + count*8 <= size, 'Invalid swap sector')
        for i in range(count):
            rid, address = fields(level.archive, offset - 32 + table + i*8, 'II')
            if address:
                if group < 128:
                    by_resource[rid].add((group, state))
                elif group != 255:
                    check(state <= 24 and (group & 127) <= 24, 'Invalid LCS sector window')
                    hours_by_resource[rid].add((state, group & 127))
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
    # SLUS-21423 0x1ff9e0 first checks whether the geometry resource
    # is resident, then applies instance swaps. Textures can be shared by
    # multiple windows and do not determine the lifetime of an entire model.
    hours = {}
    for _, _, identity, rid, _ in level.instances:
        windows = hours_by_resource.get(rid, set())
        if identity in timed:
            check(not windows or timed[identity] in windows, 'Conflicting LCS windows')
            hours[identity, rid] = timed[identity]
        elif len(windows) == 1:
            hours[identity, rid] = next(iter(windows))
        elif windows:
            check(all(any((on <= h < off if on <= off else h >= on or h < off)
                          for on, off in windows) for h in range(24)), 'Disjoint LCS windows')
    return groups, hours


def mesh_key(level, rid, images):
    """Compare VIF geometry and raster content across region-local resource IDs."""
    raw, start, _, end = level.resource(rid)
    count, header = fields(raw, start, 'HH')
    cursor = start + 4 + header
    digest = hashlib.sha256()
    for i in range(count):
        at = start + 4 + i*22
        tex, length = fields(raw, at, 'HH')
        stop = cursor + (length & 0x7fff)
        check(stop <= end, 'Invalid LCS mesh extent')
        if tex not in images:
            images[tex] = hashlib.sha256(level.raster(tex)[0].tobytes()).digest()
        digest.update(images[tex])
        digest.update(raw[at+2:at+10])
        digest.update(raw[cursor:stop])
        cursor = stop
    return digest.digest()


def overlaps(a, b):
    """Separating axes of two projected triangles, excluding edge-only contacts."""
    for triangle in (a, b):
        for i, (x, y) in enumerate(triangle):
            u, v = triangle[i-1]
            dx, dy = y-v, u-x
            left = [s*dx+t*dy for s, t in a]
            right = [s*dx+t*dy for s, t in b]
            if min(max(left), max(right)) - max(min(left), min(right)) <= .001*math.hypot(dx, dy):
                return False
    return True


def planes(points, faces):
    for index, (a, b, c, _) in enumerate(faces):
        p, q, r = points[a], points[b], points[c]
        x, y, z = (q[j]-p[j] for j in range(3))
        u, v, w = (r[j]-p[j] for j in range(3))
        n = (y*w-z*v, z*u-x*w, x*v-y*u)
        length = math.hypot(*n)
        if length < 1.e-6:
            continue
        normal = tuple(t/length for t in n)
        axis = max(range(3), key=lambda j: abs(n[j]))
        slope = tuple(round(t/n[axis], 3) for t in n)
        span = tuple((p[j], q[j], r[j]) for j in range(3) if j != axis)
        box = tuple((min(values), max(values)) for values in span)
        yield index, slope, n[axis] > 0, normal, (p, q, r), box, tuple(zip(*span))


def paired_faces(layers):
    """Match two skins of the same surface across the opaque and transparent passes."""
    # A strip on one side can span many small triangles on the other.
    # Keep only the front of each skin, with the opaque surface facing out.
    sheets = defaultdict(list)
    paired = defaultdict(dict)
    for layer, points, faces in layers:
        for i, slope, side, normal, tri, box, projected in planes(points, faces):
            for other, j, direction, pivot, bounds, triangle, facing, kind in (sheets[slope] if layer == 6 else ()):
                if kind == 6 and side == facing:
                    continue
                if not all(min(h, high) - max(l, low) > .001
                           for (l, h), (low, high) in zip(box, bounds)):
                    continue
                if any(abs(sum((p[k]-pivot[k])*direction[k] for k in range(3))) > .001 for p in tri):
                    continue
                if overlaps(projected, triangle):
                    paired[id(faces)][i] = side == facing
                    paired[id(other)].setdefault(j, False)
            sheets[slope].append((faces, i, normal, tri[0], box, projected, side, layer))
    for _, _, faces in layers:
        if id(faces) not in paired:
            continue
        # SA culls per atomic. Preserve the reverse winding only on other
        # two-sided faces in this batch. No new vertices or surfaces are added.
        matched = paired[id(faces)]
        for i, (a, b, c, mat) in enumerate(faces[:]):
            if i not in matched:
                faces.append((a, c, b, mat))
            elif matched[i]:
                faces[i] = (a, c, b, mat)
    return set(paired)


def cell_batches(units, level, rasters):
    # Keep a single coordinate in memory. Never join two script states or
    # compare a timed window with an unrelated permanent exterior.
    for _, rows in groupby(sorted(units.items()), key=lambda item: item[0][0]):
        batches = []
        layers = defaultdict(list)
        for binding, unit in rows:
            _, layer, group, hours = binding
            for cell in unit.parts():
                meshes = list(geometries(cell, level, rasters))
                if not meshes and cell.sources:
                    cell.sources.clear()
                    meshes = list(geometries(cell, level, rasters))
                check(meshes or not (cell.triangles or cell.spheres), 'Empty LCS collision cell')
                for part, mesh in enumerate(meshes):
                    if layer in (3, 6) and mesh[3]:
                        layers[group, hours].append((layer, mesh[0], mesh[3]))
                    batches.append((binding, cell, part, mesh))
        paired = set()
        for group in layers.values():
            if any(layer == 6 for layer, _, _ in group):
                paired.update(paired_faces(group))
        for binding, cell, part, mesh in batches:
            yield binding, cell, part, mesh, id(mesh[3]) in paired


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


def link_cell_lods(instances, passes, page_size=1000):
    """Link the opaque detail pass to the exterior LOD in the same SA IPL."""
    layers = defaultdict(lambda: {1: [], 3: []})
    for index, (region, center, layer, faces) in passes.items():
        if layer in (1, 3) and faces:
            layers[index // page_size, region, center][layer].append((faces, index))
    linked = set()
    for pair in layers.values():
        # SA shares collision on a one-to-one link. Additional batches keep
        # their own bounds and draw distances, including collision-only cells.
        for (_, far), (_, near) in zip(sorted(pair[1], reverse=True), sorted(pair[3], reverse=True)):
            prefix, old = instances[near].rsplit(', ', 1)
            check(old == '-1' and far != near, 'Invalid LCS LOD link')
            instances[near] = f'{prefix}, {far % page_size}'
            linked.add(int(prefix.split(',', 1)[0]))
    return linked


def cell_center(matrix):
    x, y = (math.floor(v/64)*64+32 for v in matrix[12:14])
    return x, y, 0


def redundant_draws(candidates):
    """Keep the region with a local LOD/detail pair, then prefer its physical cell."""
    skip = set()
    for copies in candidates.values():
        # The same placement can be relative to different sector origins.
        # Compare the deltas directly to avoid rounding across a cell boundary.
        clusters = []
        for row in copies:
            for cluster in clusters:
                if math.dist(row[2], cluster[0][2]) < 1/4096:
                    cluster.append(row)
                    break
            else:
                clusters.append([row])
        for cluster in clusters:
            # Neighbouring banks may carry all swap variants with no
            # visibility table. Keep the tagged copies, one owner per state.
            states = {row[4] for row in cluster if row[4]}
            if states and len({row[0] for row in cluster}) > 1:
                skip.update((row[0], row[1]) for row in cluster if not row[4])
            else:
                states.add(None)
            for state in states:
                draws = [row for row in cluster if row[4] == state]
                if draws:
                    owner = max(draws, key=lambda row: row[3])[0]
                    skip.update((row[0], row[1]) for row in draws if row[0] != owner)
    return skip


def shared_draws(disc, entities):
    # SLUS-21423 0x1FDBD8 releases the old region before loading the next.
    # SA mounts them together. Compare render instances before batching so
    # each collision cell, script swap and original time window stays intact.
    candidates = defaultdict(list)
    for number, region in enumerate(LEVELS, 1):
        level = Level(disc, region)
        groups, timed = swap_groups(level)
        physical = {cell_center(m) for _, m in entities[number]}
        layers = defaultdict(set)
        meshes, images = {}, {}
        draws = []
        for key, (_, matrix, _, _) in level.instances.items():
            slot, state, identity, rid, layer = key
            if not layer or (slot >= 0 and (-1, -1, identity, rid, layer) in level.instances):
                continue
            group = (slot, state) if slot >= 0 else groups.get((identity, rid))
            hours = timed.get((identity, rid), ())
            center = cell_center(matrix)
            if not group and not hours:
                layers[center].add(layer)
            if rid not in meshes:
                meshes[rid] = mesh_key(level, rid, images)
            axes = tuple(matrix[i] for i in range(12) if i % 4 != 3)
            signature = layer, hours, axes, meshes[rid]
            draws.append((signature, key, matrix[12:15], center, group))
        for signature, key, point, center, group in draws:
            priority = ({1, 3} <= layers[center], center in physical, 3 in layers[center])
            candidates[signature].append((region, key, point, priority, group))
        del level
    return redundant_draws(candidates)


def make_city(disc, objects, maps, ids, report, props):
    from renderware import dff, mesh_bounds
    from convert import pack_texture_dictionaries
    samplers = []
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
        members.append((key+'.dff', physical_model(key, sphere)))
        flags = model_flags(disc.game, disc.models[slot])
        definitions.append(f'{model}, {key}, generic, {PHYSICAL_DRAW_DISTANCE}, {flags}')
        bindings.append(f'building {slot} {model_key:08x} {model}')
    dummies = 0
    for line in (maps/'entities.tsv').read_text().splitlines()[1:]:
        pool, slot, model, region, area, *values = line.split()
        if int(area):
            continue
        if int(pool) == 2 or int(model) in buildings:
            matrix = list(map(float, values))
            _, quat = placement(matrix)
            coords = ', '.join(map(str, (*matrix[12:15], *quat)))
            if int(pool) == 2:
                # The dummy's own streamed DFF and COL must disappear together.
                check(int(model) in props, 'Unbound LCS dummy')
                dummies += int(props[int(model)] is not None)
                instances.append(f'{5000+int(model)}, lcm{model}, 0, {coords}, -1')
            else:
                instances.append(f'{10000+int(model)}, lcp{model}, 0, {coords}, -1')
            continue
        if int(model) in objects:
            entities[max(1, int(region))].append((int(model), list(map(float, values))))
    check(0 < dummies < 2450, 'LCS dummy pool capacity')
    report(f'LCS dynamic placements: {dummies}')
    check(len(definitions) == len(buildings) and instances and len(members) == len(buildings),
          'Missing physical building entries')
    passes = {}
    duplicates = shared_draws(disc, entities)
    for number, region in enumerate(LEVELS, 1):
        report('Packing SA streaming cells for '+region)
        level = Level(disc, region)
        cells = {}
        visual = {}
        groups, timed = swap_groups(level)
        repeated = 0
        for instance, (_, matrix, _, _) in level.instances.items():
            slot, state, identity, rid, layer = instance
            # An overlay contains copies of the base sector. Stream only
            # its new resources and let the script switch their visibility.
            if layer == 0 or (slot >= 0 and (-1, -1, identity, rid, layer) in level.instances):
                continue
            center = cell_center(matrix)
            group = (slot, state) if slot >= 0 else groups.get((identity, rid))
            hours = timed.get((identity, rid), ())
            # Keep the original collision anchors even if another region
            # owns the draw. Moving a cell can overflow signed COL3 vertices.
            physical_cell = layer == 3 and not group and not hours
            if physical_cell:
                cells.setdefault(center, Cell(center))
            if (region, instance) in duplicates:
                repeated += 1
                continue
            if physical_cell:
                cells[center].sources.append((rid, matrix))
            else:
                key = center, layer, group or (0, 0), hours
                visual.setdefault(key, Cell(center)).sources.append((rid, matrix))
        for model, m in entities[number]:
            key = cell_center(m)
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
        # Keep nearby passes in the same TXD batch, with separate IDE render states.
        units = {**visual, **{(c, 3, (0, 0), ()): cell for c, cell in cells.items()}}
        for binding, cell, part, mesh, paired in cell_batches(units, level, rasters):
            center, layer, (group, state), hours = binding
            pos, uv, colors, faces, textures, needed = mesh
            slot = next(ids)
            check(slot > 10000 + max(buildings), 'LCS streaming ID overlap')
            if group:
                bindings.append(f'swap {group} {state} {slot}')
            key = f'lcb{slot}'
            bounds = mesh_bounds(pos) if faces else collision_bounds(cell)
            if textures:
                samplers.append(key + '\t' + '\t'.join(f'{k} {maximum} {clamp}'
                                                       for _, k, maximum, clamp in textures))
            materials = [(tex, 6 if maximum else 2) for tex, _, maximum, _ in textures]
            data = (dff(key, pos, uv, colors, faces, materials, bounds=bounds) if faces
                    else physical_model(key, bounds[2]))
            members.append((key+'.dff', data))
            collision.extend((Cell(center) if part else cell).collision(key, bounds))
            physical = not part and (cell.triangles or cell.spheres)
            flags = PASS_FLAGS[layer] if paired else TWO_SIDED | PASS_FLAGS[layer]
            info = dict(name=key, id=slot, distance=PHYSICAL_DRAW_DISTANCE if physical else 330,
                        flags=flags, hours=hours)
            batches.append((info, needed))
            # SA area 13 follows visible script swaps across interior transitions.
            area = 13 if group else 0
            if not group and not hours and cell.sources and layer in (1, 3):
                passes[len(instances)] = (region, center, layer, len(faces))
            instances.append(f'{slot}, {key}, {area}, {center[0]}, {center[1]}, {center[2]}, 0, 0, 0, 1, -1')
        members.extend(sorted(pack_texture_dictionaries({'lcb'+region: batches}).items()))
        for info, _ in batches:
            row = (info['id'], info['name'], info['txd'], info['distance'], info['flags'], *info['hours'])
            definitions.append(', '.join(map(str, row)))
        report(f'{region}: skipped {repeated} shared draws')
        del level
    linked = link_cell_lods(instances, passes)
    report(f'LCS native IPL LOD links: {len(linked)}')
    for index, row in enumerate(definitions):
        fields_ = row.split(', ')
        if int(fields_[0]) in linked:
            fields_[3] = str(PHYSICAL_DRAW_DISTANCE)
            definitions[index] = ', '.join(fields_)
    check(0 < len(instances) < 12000, 'LCS building pool capacity')
    defined = {row.split(',')[0] for row in definitions}
    placed = {row.split(',')[0] for row in instances}
    # The shared object definitions follow the map batches in runtime().
    check(len(defined) == len(definitions) and placed <= defined | {str(5000+i) for i in props},
          'Invalid LCS world definitions')
    for binding in bindings:
        kind, _, _, model = binding.split()
        check(model in defined and (kind != 'swap' or model in placed), 'Unbound LCS building')
    return definitions, instances, members, collision, bindings, samplers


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
    from tools.Installer.lcs_tables import pedestrian_groups
    pedestrian_groups(disc.game, out/'data/paths')
    maps = work/'world/data/maps'
    objects = static_collisions(disc, maps)
    models = archive_members(work/'models2/models/gta3.img')
    with (work/'models2/.install/roster.tsv').open(encoding='ascii') as source:
        roster = [row for row in csv.DictReader(source, delimiter='\t') if row['type'] == 'mdl'
                  and row['class'] in ('object', 'weapon')]
    props = {}
    for row in roster:
        if row['class'] == 'object':
            slot = int(row['slot'])
            ptr = disc.models[slot]
            props[slot] = object_profile(disc.game, ptr, model_flags(disc.game, ptr, atomic=True))
    definitions, instances, members, collision, bindings, samplers = make_city(
        disc, objects, maps, iter(range(19999, 9999, -1)), report, props)
    for row in roster:
        slot = int(row['slot'])
        tx = int(row['textureSlot'])
        check(0 <= slot < 5000 and tx >= 0, 'LCS model outside streaming range')
        distance, flags = 180, 0
        if slot in props:
            ptr = disc.models[slot]
            flags = model_flags(disc.game, ptr, atomic=True)
            distance = min(PHYSICAL_DRAW_DISTANCE, max(4, math.ceil(fields(disc.game, ptr+40, 'f')[0])))
        definitions.append(f'{5000+slot}, lcm{slot}, lct{tx}, {distance}, {flags}')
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
    (target/'samplers.tsv').write_text('\n'.join(samplers)+'\n', 'ascii')
    (target/'bindings.tsv').write_text('\n'.join(bindings)+'\n', 'ascii')
    check(len(set(props.values())) < 150, 'SA object profile capacity')
    profiles = [f'lcm{slot} {values}' for slot, values in props.items() if values]
    (out/'data/object.dat').write_text('\n'.join([*profiles, '*', '']), 'ascii')
    ordinary = [row for row in definitions if row.count(',') == 4]
    timed = [row for row in definitions if row.count(',') == 6]
    check(len(ordinary) + len(timed) == len(definitions), 'Invalid LCS model row')
    (target/'lcworld.ide').write_text('\n'.join(['objs', *ordinary, 'end', 'tobj', *timed, 'end', '']), 'ascii')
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
    models = archive_members(work/'models2/models/gta3.img', trim=True)
    from vcs_model_assets import chunks
    players, bindings, characters = [], [], []
    host_slots = iter(sorted({int(key) for key in re.findall(rb'(?m)^(\d+),', peds)
                              if 25 <= int(key) < 265}))
    seen = set()
    with (work/'models2/.install/roster.tsv').open(encoding='ascii') as table:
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
    world = (work/'runtime15/data/lcworld.dat').read_text('ascii').splitlines()
    lines = [line for line in world if line.startswith('IMG ')]
    lines.append(r'IMG UPDATE\GTALCS\MODELS\LCPLAYER.IMG')
    lines += [r'IMG DATA\PATHS\CARREC.IMG', r'IMG MODELS\CUTSCENE.IMG', 'SPLASH loadsc2']
    lines += [line for line in world if line.startswith('IDE ')] + retained
    lines += ['SPLASH loadsc2'] + [line for line in world if line.startswith('IPL ')] + ['SPLASH loadsc4']
    (data/'gta_lcs.dat').write_text('\n'.join(lines)+'\n', 'ascii')
    (private/'scr.scm').write_bytes(mission_pack.bootstrap(b'LCSBOOT', b'LCS5'))
    (private/'text.gxt').write_bytes(mission_pack.pack_text('Liberty City Stories'))

