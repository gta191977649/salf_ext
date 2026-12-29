"""Retarget gameplay jaw axes when packaging the DLC. Never process cutscene clumps.

Use column vectors. The frame is local to the head and the skin matrix maps a
model vertex to jaw space. A basis change C on the right of the animated frame
must be cancelled on the left of the inverse bind. This keeps each model's
pivot, skin weights and animated vertex positions intact, including mixed lips.
"""
import struct

import numpy as np

from tools.Assets.disc import check

HEAD, JAW = 5, 8
# The PS2 Jaw (tag 6 before remapping) rests at +90 degrees around local Y.
PS2_REST = np.array([0., 1., 0., 1.]) / np.sqrt(2.)


def rotation(q):
    x, y, z, w = q / np.linalg.norm(q)
    return np.array([[1-2*(y*y+z*z), 2*(x*y-z*w), 2*(x*z+y*w)],
                     [2*(x*y+z*w), 1-2*(x*x+z*z), 2*(y*z-x*w)],
                     [2*(x*z-y*w), 2*(y*z+x*w), 1-2*(x*x+y*y)]])


def anim_records(bank):
    check(bank[:4] == b'ANP3' and struct.unpack_from('<I', bank, 4)[0]+8 == len(bank), 'ped bank')
    cursor = 36
    for _ in range(struct.unpack_from('<I', bank, 32)[0]):
        name, count, size, _ = struct.unpack_from('<24s3I', bank, cursor)
        end = cursor+36+36*count+size
        check(end <= len(bank), 'truncated animation')
        yield name.partition(b'\0')[0].decode('ascii').lower(), bank[cursor:end]
        cursor = end
    check(cursor == len(bank), 'animation bounds')


def tracks(clip):
    count, size = struct.unpack_from('<II', clip, 24)
    check(0 < count <= 32 and len(clip) == 36 + count*36 + size, 'invalid ped animation')
    cursor = 36
    result = {}
    for _ in range(count):
        kind, length, tag = struct.unpack_from('<III', clip, cursor+24)
        check(kind in (3, 4) and length and tag not in result, 'invalid ped bone track')
        cursor += 36
        stride = 5 if kind == 3 else 8
        result[tag] = np.frombuffer(clip, '<i2', length*stride, cursor).reshape(-1, stride)
        cursor += length*stride*2
    check(cursor == len(clip), 'ped animation length')
    return result


def neutral(source):
    """Read the native SA neutral from the unchanged host bank, never the DLC."""
    idle = next(clip for name, clip in anim_records(source) if name == 'idle_stance')
    keys = tracks(idle)[JAW]
    q = keys[0, :4].astype(float)
    check(4093 < np.linalg.norm(q) < 4099 and np.all(keys[:, :4] == q), 'SA jaw rest')
    return q / np.linalg.norm(q)


def retarget_bank(bank, target):
    """Keep partial gestures sparse. Give full PS2 motions an explicit rest jaw."""
    from vcs_traffic_animations import multiply, unit
    result = bytearray(bank[:36])
    for _, raw in anim_records(bank):
        clip = bytearray(raw)
        channels = tracks(clip)
        if JAW in channels:
            keys = channels[JAW]
            check(keys.shape[1] == 5, 'translated gameplay jaw')
            quats = keys[:, :4].astype(float)
            check(np.all(np.abs(np.linalg.norm(quats, axis=1)-4096) < 4), 'invalid jaw quaternion')
            rest = PS2_REST
            # Rotations in some head-only gestures are authored as offsets
            # around identity. Preserve the small motion relative to key 0.
            if abs(np.dot(unit(quats[0]), rest)) < .9:
                # Some full-body special styles have a different bind pose.
                # A constant jaw carries no expression. Only change basis
                # for moving offsets when the clip is a head-only gesture.
                fixed = np.all(np.all(quats == quats[0], axis=1) | np.all(quats == -quats[0], axis=1))
                check(fixed or (channels.keys() <= {4, HEAD, JAW} and
                                np.all(np.abs(quats @ unit(quats[0])) > 4096*.98)),
                      'unrecognised jaw reference')
                rest = np.array(unit(quats[0]))
            basis = multiply(rest * [-1, -1, -1, 1], target)
            for row, q in zip(keys, quats):
                row[:4] = np.rint(np.array(multiply(q, basis)) * 4096)
        elif {0, 1, 2, HEAD, 41, 51} <= channels.keys():
            end = max(int(k[-1, 4]) for k in channels.values())
            check(end > 0 and len(channels) < 32, 'invalid full body animation')
            frames = b''.join(struct.pack('<5h', *np.rint(target*4096).astype(int), tick) for tick in (0, end))
            extra = struct.pack('<24sIII', b'bone_8', 3, 2, JAW) + frames
            count, size = struct.unpack_from('<II', clip, 24)
            struct.pack_into('<II', clip, 24, count+1, size+len(frames))
            result.extend(clip)
            result.extend(extra)
            continue
        result.extend(clip)
    struct.pack_into('<I', result, 4, len(result)-8)
    return bytes(result)


def retarget_model(data, target):
    """Change the existing leaf in a converted, 32-slot SA gameplay clump."""
    from vcs_model_assets import SA_PED_BONES, chunks
    model = bytearray(data)

    def one(bounds, key):
        (item,) = [(start, end) for kind, start, end in chunks(model, *bounds) if kind == key]
        return item

    kind, start, end = next(chunks(model, 0, len(model)))
    check(kind == 16, 'ped clump')
    frames = one((start, end), 14)
    header, *extensions = chunks(model, *frames)
    count = struct.unpack_from('<I', model, header[1])[0]
    check(count == len(extensions) and header[2]-header[1] == 4+count*56, 'ped frame count')
    nodes = {}
    palette = {}
    for i, (_, begin, finish) in enumerate(extensions):
        for key, at, limit in chunks(model, begin, finish):
            if key != 0x11E:
                continue
            tag, n = struct.unpack_from('<ii', model, at+4)
            check(tag not in nodes, 'duplicate bone tag')
            nodes[tag] = i
            if n:
                check(n == len(SA_PED_BONES) and at+20+n*12 == limit, 'ped palette size')
                palette = {t: slot for t, slot, _ in struct.iter_unpack('<iii', model[at+20:limit])}
    check(palette == {tag: i for i, (tag, _) in enumerate(SA_PED_BONES)}, 'ped palette order')
    first = header[1]+4
    parents = [struct.unpack_from('<i', model, first+i*56+48)[0] for i in range(count)]
    check(parents[nodes[JAW]] == nodes[HEAD] and nodes[JAW] not in parents, 'jaw must be a leaf on head')
    frame = np.frombuffer(model, '<f4', 12, first+nodes[JAW]*56).reshape(4, 3).T
    check(np.max(np.abs(frame[:, :3]-rotation(PS2_REST))) < .06, 'unexpected source jaw orientation')
    basis = rotation(PS2_REST).T @ rotation(target)
    geometry_list = one((start, end), 26)
    meshes = 0
    for kind, begin, finish in chunks(model, *geometry_list):
        if kind != 15:
            continue
        at, _ = one((begin, finish), 1)
        vertices = struct.unpack_from('<I', model, at+8)[0]
        skin, limit = one(one((begin, finish), 3), 0x116)
        matrix = skin+4+model[skin+1]+vertices*20
        check(model[skin] == len(palette) and matrix+64*len(palette)+12 == limit, 'ped skin size')
        inverse = np.frombuffer(model, '<f4', 16*len(palette), matrix).reshape(-1, 4, 4).transpose(0, 2, 1)
        jaw = inverse[palette[JAW], :3]
        head = inverse[palette[HEAD], :3]
        check(np.allclose(frame[:, :3] @ jaw + np.outer(frame[:, 3], [0, 0, 0, 1]), head, atol=1e-4),
              'jaw bind and skin disagree')
        jaw[:] = basis.T @ jaw
        meshes += 1
    check(meshes, 'missing ped skin')
    frame[:, :3] = frame[:, :3] @ basis
    return bytes(model)


def retarget_roster(img, models, target):
    names = {(m['stream']+'.dff').encode() for m in models if m['kind']=='ped' and m.get('stream')}
    count = struct.unpack_from('<I', img, 4)[0]
    check(img[:4] == b'VER2' and 0 < count <= (len(img)-8)//32, 'roster directory')
    for sector, length, packed, raw in struct.iter_unpack('<IHH24s', img[8:8+32*count]):
        name = raw.rstrip(b'\0')
        if name not in names:
            continue
        names.remove(name)
        begin, end = sector*2048, (sector+length)*2048
        check(not packed and 8+32*count <= begin < end <= len(img), 'roster model bounds')
        img[begin:end] = retarget_model(img[begin:end], target)
    check(not names, 'missing gameplay ped')
