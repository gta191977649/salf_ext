"""PS2 Liberty City sector and resource readers. References: storiesconv/streamworld.h and g3DTZ."""
from collections import Counter
import math
import struct

from tools.Assets.disc import check, u32
from tools.Installer.lcs_disc import LEVELS, fields, inflate


class Level:
    def __init__(self, disc, region):
        self.region = region
        self.data = b = inflate(disc.small('MODELS/' + region + '.LVZ'), b'DLRW', 16 << 20)
        self.archive = disc.small('MODELS/' + region + '.IMG', 320 << 20)
        self.count = u32(b, 0x19c)
        table = u32(b, 32)
        self.sources = {}
        for index in range(self.count):
            p = u32(b, table + index*8)
            if p:
                check(32 <= p < len(b), 'Invalid resident resource')
                self.sources[index] = (p, 0, len(b))
        self.instances = {}
        self.sectors = []
        self.swap_rows = []
        first = u32(b, 36)
        cells = {}
        for y in range(46):
            start, x, end = fields(b, 36+y*8, 'III')
            check(first <= start <= end <= len(b) and not (end-start) % 32, 'Invalid LCS row')
            for h in range(start, end, 32):
                cells[(h-first)//32] = (x, y, -1, -1)
                x += 1
        self.exterior = len(cells)
        n, table = fields(b, 0x330, 'II')
        for i in range(n):
            x, y, slot, state, sector = fields(b, table + i*6, '4BH')
            check(sector not in cells, 'Overlapping interior')
            cells[sector] = (x, y, slot, state)
        self.cells = cells
        i = 0
        while b[first+32*i:first+32*i+4] == b'DLRW':
            self.sector(first + 32*i, i)
            i += 1
        check(cells and max(cells) < i, 'Truncated sector table')

    def sector(self, header, index):
        size, offset = fields(self.data, header+8, 'I12xI')
        base = offset-32
        raw = self.archive
        check(40 <= size and base+size <= len(raw), 'Sector outside IMG')
        table, count = fields(raw, offset, 'IH')
        check(not count or 32 <= table <= size-8*count, 'Invalid resource list')
        for j in range(count):
            rid, p = fields(raw, base+table+j*8, 'II')
            if p:
                check(rid < self.count and 32 <= p < size, 'Invalid resource address')
                self.sources.setdefault(rid, (base+p, base, base+size))
        self.sectors.append((offset, size))
        if index not in self.cells:
            return
        x, y, slot, state = self.cells[index]
        origin = (100*x - 1950 - (y & 1)*50, y*86.6 - 1956.7)
        passes = fields(raw, offset+8, '8I')
        for layer, (start, end) in enumerate(zip(passes, passes[1:])):
            check(32 <= start <= end <= size and (end-start) % 80 == 0, 'Invalid LCS draw list')
            for pos in range(base+start, base+end, 80):
                ident, rid, *bounds = fields(raw, pos, 'HH4e')
                key = (slot, state, ident & 0x7fff, rid, layer)
                if key not in self.instances:
                    matrix = list(fields(raw, pos+16, '16f'))
                    matrix[12] += origin[0]
                    matrix[13] += origin[1]
                    self.instances[key] = (index, matrix, bounds, ident >> 15)
        count, table = fields(raw, offset+40, 'H2xI')
        check(not count or 32 <= table <= size-4*count, 'Invalid sector swaps')
        for j in range(count):
            self.swap_rows.append((index, *fields(raw, base+table+j*4, 'BBH')))

    def resource(self, rid):
        p, base, end = self.sources[rid]
        return self.data if end == len(self.data) and not base else self.archive, p, base, end

    def mesh(self, rid):
        from leeds import mesh
        raw, p, _, end = self.resource(rid)
        count, header = fields(raw, p, 'HH')
        check(count <= 2048 and header >= count*22, 'Bad LCS geometry header')
        cursor = p + 4 + header
        for i in range(count):
            material, length, u, v, k = fields(raw, p+4+i*22, '2H2eh')
            stop = cursor + (length & 0x7fff)
            check(stop <= end, 'Truncated LCS geometry')
            yield material, k, mesh(raw, cursor, stop, (u, v))
            cursor = stop

    def raster(self, rid):
        from leeds import raster
        raw, p, base, end = self.resource(rid)
        check(base+32 <= p <= end-8, 'Invalid LCS raster')
        # LCS stores just the pixel pointer and flags. VCS prepends two more words.
        return raster(raw, p-8, base)


def collisions(disc):
    """Expose CColModel with the field order expected by the shared COL3 encoder."""
    from modeldata import serialize_collision
    surfaces = Counter()
    for e in disc.entries:
        if e.kind != 'col':
            continue
        data = bytearray(e.read(disc.archive))
        at = 32
        while u32(data, at) != 0xffffffff:
            model, p = fields(data, at, 'II')
            at += 8
            check(model < len(disc.models) and 32 <= p <= len(data)-96, 'Bad collision record')
            spheres, boxes, triangles = fields(data, p+48, '3H')
            original = data[p+48:p+84]
            struct.pack_into('<3H', data, p+48, boxes, triangles, spheres)
            data[p+56:p+80] = original[12:]
            result = serialize_collision(f'lco{model}', data, p, surfaces)
            data[p+48:p+84] = original
            if result:
                yield e.slot, model, result


def geometry(level, rid, axes, key, textures):
    from renderware import dff, txd_texture
    points, uvs, colors, faces, materials = [], [], [], [], []
    needed = {}
    vertices = {}
    for tid, _, (positions, uv, rgba) in level.mesh(rid):
        if tid not in textures:
            levels = level.raster(tid)
            tex = f'lc{level.region}{tid}'
            textures[tid] = (tex, txd_texture(tex, levels), 6 if len(levels) > 1 else 2)
        tex, native, filtering = textures[tid]
        needed[tex] = native
        material = len(materials)
        materials.append((tex, filtering))
        strip = []
        for pos, coords, color in zip(positions, uv, rgba):
            index = vertices.setdefault((pos, coords, color), len(vertices))
            if index == len(points):
                points.append(tuple(sum(pos[i]*axes[i][j] for i in range(3)) for j in range(3)))
                uvs.append(coords)
                colors.append(color)
            strip.append(index)
        for i in range(len(strip)-2):
            a, b, c = strip[i:i+3]
            if i & 1:
                b, c = c, b
            if a != b and b != c and c != a:
                faces.append((a, b, c, material))
    return (dff(key, points, uvs, colors, faces, materials) if faces else None), needed


def placement(matrix):
    from convert import local_rotation
    from tools.Assets.player_world import ipl_quaternion
    check(all(math.isfinite(matrix[i]) for i in range(15) if i % 4 != 3), 'Invalid transform')
    try:
        basis, rotation = local_rotation(matrix)
    except ValueError:
        # A skewed or degenerate frame cannot be expressed as an IPL quaternion.
        return tuple(tuple(matrix[i:i+3]) for i in (0, 4, 8)), (0, 0, 0, 1)
    scales = tuple(round(sum(matrix[i*4+j]*axis[j] for j in range(3)), 4)
                   for i, axis in enumerate(basis))
    return tuple(tuple(scale if i == j else 0 for j in range(3))
                 for i, scale in enumerate(scales)), ipl_quaternion(rotation)


def region_assets(level, ids, folder, report):
    from convert import pack_texture_dictionaries
    from renderware import img
    region = level.region
    models, textures, assets = {}, {}, []
    groups = []
    records = ['slot\tstate\tinstance\tresource\tpass\tsector\tflag\tid\tmodel\tx\ty\tz\tqx\tqy\tqz\tqw']
    instances = []
    # Stream overlays can repeat the entire exterior. Retain only interior deltas.
    for (slot, state, ident, rid, layer), (sector, matrix, bounds, flag) in level.instances.items():
        if slot >= 0 and (-1, -1, ident, rid, layer) in level.instances:
            continue
        axes, q = placement(matrix)
        token = rid, axes
        if token not in models:
            key = f'lc{region[:3]}{len(models)}'
            raw, needed = geometry(level, rid, axes, key, textures)
            if raw:
                info = dict(name=key, id=next(ids), distance=0)
                groups.append((info, needed))
                models[token] = info
                assets.append((key + '.dff', raw))
            else:
                models[token] = None
        info = models[token]
        transform = (*matrix[12:15], *q)
        row = (slot, state, ident, rid, layer, sector, flag,
               info['id'] if info else -1, info['name'] if info else 'empty', *transform)
        records.append('\t'.join(map(str, row)))
        if info:
            info['distance'] = max(info['distance'], (900, 500, 300, 250, 250, 250, 250)[layer])
            if slot < 0:
                instances.append(', '.join(map(str, (info['id'], info['name'], 0, *transform, -1))))
    dictionaries = pack_texture_dictionaries({'lc'+region: groups})
    assets.extend(sorted(dictionaries.items()))
    img(folder / 'models' / (region + '.img'), assets)
    maps = folder / 'data/maps'
    definitions = [f"{i['id']}, {i['name']}, {i['txd']}, {i['distance']}, 0" for i, _ in groups]
    (maps / (region + '.ide')).write_text('\n'.join(['objs', *definitions, 'end', '']), encoding='ascii')
    (maps / (region + '.tsv')).write_text('\n'.join(records)+'\n', encoding='ascii')
    with (maps / (region + '.swaps')).open('w', encoding='ascii') as file:
        print('sector\tslot\tstate\tchild', file=file)
        for row in level.swap_rows:
            print(*row, sep='\t', file=file)
    lists = []
    for start in range(0, len(instances), 2000):
        filename = f'{region}{start//2000}.ipl'
        (maps / filename).write_text('\n'.join(['inst', *instances[start:start+2000], 'end', '']), encoding='ascii')
        lists.append(filename)
    report(f'{region}: {len(groups)} models, {len(textures)} textures, {len(instances)} exterior placements')
    return lists


def world(disc, out, report, decoder):
    from tools.Installer.lcs_media import radar, write_radar
    (out / 'models').mkdir(parents=True, exist_ok=True)
    maps = out / 'data/maps'
    maps.mkdir(parents=True, exist_ok=True)
    ids = iter(range(19999, 1099, -1))
    lists = []
    tiles, rows = {}, []
    for region in LEVELS:
        report('Converting LCS region ' + region)
        level = Level(disc, region)
        radar(level, tiles, rows)
        lists.extend(region_assets(level, ids, out, report))
        del level
    write_radar(out, tiles, rows, decoder)
    lines = [f'IMG UPDATE\\GTALCS\\MODELS\\{r.upper()}.IMG' for r in LEVELS]
    lines.extend(f'IDE UPDATE\\GTALCS\\DATA\\MAPS\\{r.upper()}.IDE' for r in LEVELS)
    lines.extend(f'IPL UPDATE\\GTALCS\\DATA\\MAPS\\{f.upper()}' for f in lists)
    (out / 'data/city.dat').write_text('\n'.join(lines)+'\n', encoding='ascii')
    inventory = ['bank\tmodel\toffset\tsize']
    with (maps / 'city.col').open('wb') as stream:
        for bank, model, col in collisions(disc):
            inventory.append(f'{bank}\t{model}\t{stream.tell()}\t{len(col)}')
            stream.write(col)
    (maps / 'collisions.tsv').write_text('\n'.join(inventory)+'\n', encoding='ascii')
    pools = ['pool\tslot\tmodel\tlevel\tarea\tmatrix']
    for pool in (36, 40, 44):
        data = disc.game
        objects, flags, count = fields(data, u32(data, pool), '3I')
        check(objects + count*96 <= len(data) and flags + count <= len(data), 'Bad LCS pool')
        for slot in range(count):
            if data[flags+slot] & 128:
                continue
            p = objects + slot*96
            model, region, area = fields(data, p+88, 'HBB')
            check(model < len(disc.models), 'Invalid entity model')
            matrix = fields(data, p, '16f')
            pools.append('\t'.join(map(str, ((pool-36)//4, slot, model, region, area, *matrix))))
    (maps / 'entities.tsv').write_text('\n'.join(pools)+'\n', encoding='ascii')
