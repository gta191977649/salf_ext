"""Bind the 24-node LCS pedestrian hierarchy to SA's 32-node animation order."""
import struct

from tools.Assets.disc import check, u32
from tools.Installer.lcs_disc import fields, name


def adapt_pedestrian(source):
    from vcs_model_assets import SA_PED_BONES, SA_EXTRA_BONES, chunks, compose, rw_chunk
    data = bytearray(source)
    _, at, end = next(row for row in chunks(data, 12, len(data)) if row[0] == 14)
    head, *extensions = chunks(data, at, end)
    frames = bytearray(data[head[1]+4:head[2]])
    check(len(frames) == 56*len(extensions) and u32(data, head[1]) == len(extensions), 'Bad pedestrian frames')
    hierarchy = None
    indices = {}
    tags = {}
    for index, (_, start, limit) in enumerate(extensions):
        plugins = {kind: (p, q) for kind, p, q in chunks(data, start, limit)}
        if 0x11e not in plugins:
            continue
        p, q = plugins[0x11e]
        key, count = fields(data, p+4, 'ii')
        if count:
            check(hierarchy is None and q-p == 20+count*12, 'Bad LCS hierarchy')
            hierarchy = p, q
        a, b = plugins[0x253f2fe]
        # Both 54/55 and 2000/2001 appear on disc. The two toe frame names are stable.
        label = name(data[a:b]).replace('_', ' ').lower()
        tag = {'l toe0': 44, 'r toe0': 54}.get(label, key)
        check(tag not in indices and key not in tags, 'Duplicate pedestrian bone')
        indices[tag] = index
        tags[key] = tag
        struct.pack_into('<i', data, p+4, tag)

    added = {8: (5, 'Jaw'), **SA_EXTRA_BONES}
    target = {tag: i for i, (tag, _) in enumerate(SA_PED_BONES)}
    check(hierarchy and indices.keys() == target.keys()-added.keys(), 'Unexpected pedestrian skeleton')
    origin, limit = hierarchy
    old = {tags[key]: i for key, i, _ in struct.iter_unpack('<iii', data[origin+20:limit])}
    check(old.keys() == indices.keys() and set(old.values()) == set(range(len(old))), 'Bad HAnim indices')
    mapping = {i: target[tag] for tag, i in old.items()}
    tree = bytearray(data[origin:origin+20])
    struct.pack_into('<I', tree, 8, len(target))
    for tag, flags in SA_PED_BONES:
        tree.extend(struct.pack('<iii', tag, target[tag], flags))

    bind = {tag: fields(frames, indices[tag]*56+36, '3f') for tag in (2, 41, 51)}
    for tag in (41, 51):
        thigh, spine = indices[tag]*56, indices[2]*56
        check(u32(frames, thigh+48) == indices[2] and u32(frames, spine+48) == indices[1],
              'Invalid LCS thigh parent')
        transform = compose(fields(frames, thigh, '12f'), fields(frames, spine, '12f'))
        struct.pack_into('<12fi', frames, thigh, *transform, indices[1])

    plugins = bytearray()
    for _, start, end in extensions:
        child = b''.join(rw_chunk(kind, tree) if p == origin else data[p-12:q]
                         for kind, p, q in chunks(data, start, end))
        plugins.extend(rw_chunk(3, child))
    for tag, (parent, label) in added.items():
        frames.extend(struct.pack('<12fiI', 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, indices[parent], 0))
        node = rw_chunk(0x11e, struct.pack('<iii', 256, tag, 0))
        plugins.extend(rw_chunk(3, node+rw_chunk(0x253f2fe, label.encode('ascii')+b'\0')))
    frame_list = rw_chunk(1, struct.pack('<I', len(frames)//56)+frames) + plugins

    def skin(raw, vertices):
        bones, used, weights, _ = raw[:4]
        start = 4+used
        stop = start+4*vertices
        matrices = stop+16*vertices
        check(vertices and bones == len(old) and len(raw) == matrices+64*bones+12 and raw[-12:] == bytes(12),
              'Invalid LCS skin length')
        remapped = bytes(mapping[i] for i in raw[start:stop])
        palette = bytes(sorted(mapping[i] for i in raw[4:start]))
        inverse = bytearray()
        for tag in target:
            src = added[tag][0] if tag in added else tag
            p = matrices+64*old[src]
            inverse.extend(raw[p:p+64])
        return bytes((len(target), used, weights, 0)) + palette + remapped + raw[stop:matrices] + inverse + raw[-12:]

    def rebuild(start, end, vertices=0):
        for kind, p, q in chunks(data, start, end):
            if kind == 14:
                yield rw_chunk(kind, frame_list)
            elif kind in (3, 15, 26):
                yield rw_chunk(kind, b''.join(rebuild(p, q, u32(data, p+20) if kind == 15 else vertices)))
            elif kind == 0x116:
                yield rw_chunk(kind, skin(data[p:q], vertices))
            else:
                yield data[p-12:q]
    return rw_chunk(16, b''.join(rebuild(12, len(data)))), bind
