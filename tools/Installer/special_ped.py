"""Bind the 24-bone named PS2 character without sourcing another pedestrian."""
import struct

from vcs_model_assets import chunks, rw_chunk, SA_PED_BONES, SA_EXTRA_BONES, adapt_skin, compose
from tools.Assets.disc import check


def bind_special(mesh):
    # The 24-node clump uses the index 23 for both the right toe and
    # forearm. Resolve the toe by frame name and its terminal palette slot.
    data = bytearray(mesh)
    root, begin, end = next(chunks(data, 0, len(data)))
    check(root == 16 and end == len(data), 'Invalid special character')
    frames, = [(a, b) for k, a, b in chunks(data, begin, end) if k == 14]
    header, *extensions = list(chunks(data, *frames))
    base = header[1] + 4
    check(header[2] - base == 56 * len(extensions), 'Invalid frame count')
    nodes = {}
    tree = None
    for i, (_, start, stop) in enumerate(extensions):
        plugins = {key: (p, q) for key, p, q in chunks(data, start, stop)}
        if 0x11e not in plugins:
            continue
        p, q = plugins[0x11e]
        tag, count = struct.unpack_from('<ii', data, p + 4)
        x, y = plugins[0x253f2fe]
        name = data[x:y].rstrip(b'\0').lower()
        if count:
            check(count == 24 and q == p + 20 + 12 * count and tree is None, 'Unexpected HAnim palette')
            tree = i, p, q
        tag = {b'r_toe0': 54, b'l_toe0': 44}.get(bytes(name), tag)
        check(tag not in nodes, 'Duplicate special character node')
        nodes[tag] = i
        struct.pack_into('<i', data, p + 4, tag)

    check(tree and len(nodes) == 24, 'Missing named character hierarchy')
    index, p, q = tree
    slots = {}
    for tag, slot, _ in struct.iter_unpack('<iii', data[p+20:q]):
        if slot in (19, 23):
            check(tag == slot, 'Unexpected toe palette')
            tag = 44 if slot == 19 else 54
        slots[tag] = slot
    check(nodes.keys() == slots.keys() and set(slots.values()) == set(range(24)), 'Invalid named bone order')
    target = {tag: i for i, (tag, _) in enumerate(SA_PED_BONES)}
    # Preserve bind space when changing the parent of the thighs.
    for tag in (41, 51):
        at = base + nodes[tag] * 56
        parent, = struct.unpack_from('<i', data, at + 48)
        if parent == nodes[2]:
            local = struct.unpack_from('<12f', data, at)
            spine = struct.unpack_from('<12f', data, base + nodes[2] * 56)
            struct.pack_into('<12fi', data, at, *compose(local, spine), nodes[1])
        else:
            check(parent == nodes[1], 'Unexpected special leg parent')
    hierarchy = bytearray(data[p:p+20])
    struct.pack_into('<I', hierarchy, 8, len(target))
    for tag, flags in SA_PED_BONES:
        hierarchy.extend(struct.pack('<iii', tag, target[tag], flags))
    entries = bytearray(data[base:header[2]])
    plugins = bytearray()
    for i, (_, start, stop) in enumerate(extensions):
        if i == index:
            body = b''.join(rw_chunk(k, hierarchy) if k == 0x11e else data[a-12:b]
                            for k, a, b in chunks(data, start, stop))
            plugins.extend(rw_chunk(3, body))
        else:
            plugins.extend(data[start-12:stop])
    # This stream has no jaw. Add an unweighted child with its head's
    # inverse bind matrix, just like SA's other additional leaf bones.
    extra = {**SA_EXTRA_BONES, 8: (5, 'Jaw')}
    check(slots.keys() | extra.keys() == target.keys(), 'Invalid SA palette')
    for tag, (parent, label) in extra.items():
        entries.extend(struct.pack('<12fiI', 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, nodes[parent], 0))
        plugins.extend(rw_chunk(3, rw_chunk(0x11e, struct.pack('<iii', 256, tag, 0)) +
                                rw_chunk(0x253f2fe, label.encode() + b'\0')))
    frame_list = rw_chunk(1, struct.pack('<I', len(extensions) + len(extra)) + entries) + plugins

    def rebuild(start, stop, vertices=0):
        for key, a, b in chunks(data, start, stop):
            if key == 14:
                yield rw_chunk(key, frame_list)
            elif key in (26, 15, 3):
                count = struct.unpack_from('<I', data, a + 20)[0] if key == 15 else vertices
                yield rw_chunk(key, b''.join(rebuild(a, b, count)))
            elif key == 0x116:
                skin = data[a:b]
                matrix = 4 + skin[1] + vertices * 20 + slots[5] * 64
                check(vertices and skin[0] == 24 and matrix + 64 <= len(skin) - 12, 'Invalid special skin')
                skin[-12:-12] = skin[matrix:matrix+64]
                skin[0] += 1
                yield rw_chunk(key, adapt_skin(skin, vertices, {**slots, 8: 24}, target, 'special01'))
            else:
                yield data[a-12:b]

    return rw_chunk(16, b''.join(rebuild(begin, end)))
