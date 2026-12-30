"""SLUS-21423 animation banks, camera data, audio inventory, and PS2 texture dictionaries."""
from collections import Counter
from bisect import bisect_right
import math
import re
import struct
import zlib

from tools.Assets.disc import check, u32
from tools.Installer.lcs_disc import Entry, fields, name
from tools.Installer.lcs_models import decode
from tools.Installer.lcs_tables import write_rows


def members(disc, folder):
    extent = disc.root
    for part in folder.split('/'):
        block = disc.read(*extent)
        for key, start, length, is_dir in records(block):
            if is_dir and key == part:
                check(0 < length <= 1 << 20, 'Bad ISO directory')
                extent = start, length
                break
        else:
            raise ValueError('Missing directory ' + folder)
    for key, start, length, is_dir in records(disc.read(*extent)):
        if not is_dir:
            check(re.fullmatch('[A-Z0-9_]+[.][A-Z0-9]+', key) and start+length <= disc.size, 'Invalid member')
            yield key, start, length


def records(block):
    pos = 0
    while pos < len(block):
        length = block[pos]
        if not length:
            pos = (pos//2048 + 1)*2048
            continue
        check(34 <= length <= len(block)-pos and 33+block[pos+32] <= length, 'Bad ISO entry')
        key = block[pos+33:pos+33+block[pos+32]].split(b';')[0]
        if key not in (b'\0', b'\1'):
            yield name(key), u32(block, pos+2)*2048, u32(block, pos+10), bool(block[pos+25] & 2)
        pos += length


# Untagged sequences carry an uppercase name key. Use the names present in the
# SLUS-21423 pedestrian frame lists and the corresponding SA hierarchy slots.
NODES = {0: 'Root', 1: 'Pelvis', 2: 'Spine', 3: 'Spine1', 4: 'Neck', 5: 'Head',
         21: 'Bip01 R Clavicle', 22: 'R UpperArm', 23: 'R Forearm', 24: 'R Hand', 25: 'R Finger',
         31: 'Bip01 L Clavicle', 32: 'L UpperArm', 33: 'L Forearm', 34: 'L Hand', 35: 'L Finger',
         41: 'L Thigh', 42: 'L Calf', 43: 'L Foot', 44: 'L Toe0',
         51: 'R Thigh', 52: 'R Calf', 53: 'R Foot', 54: 'R Toe0'}
NAMED_BONES = {zlib.crc32(label.upper().encode('ascii')) ^ 0xffffffff: tag for tag, label in NODES.items()}


def position_sampler(frames, fallback):
    ticks = [frame[0] for frame in frames]

    def sample(tick):
        if not frames[0][2]:
            return fallback
        i = bisect_right(ticks, tick)
        if not i or i == len(ticks):
            return frames[max(0, i-1)][2]
        fraction = (tick-ticks[i-1])/(ticks[i]-ticks[i-1])
        return tuple(a+(b-a)*fraction for a, b in zip(frames[i-1][2], frames[i][2]))
    return sample


def transform(rotation, translation, point):
    # Rotate the child translation by the unit parent quaternion before adding the parent offset.
    def cross(a, b):
        return tuple(a[i-2]*b[i-1]-a[i-1]*b[i-2] for i in range(3))
    v = rotation[:3]
    t = cross(v, point)
    u = cross(v, t)
    return tuple(translation[i]+point[i]+2*(rotation[3]*t[i]+u[i]) for i in range(3))


def animation(d, tree, remainder, bind):
    from vcs_traffic_animations import multiply, rotation_sampler
    sequence, raw_name, count, seconds = fields(d, tree, 'I24sH2xf')
    clip = name(raw_name)
    check(0 < count <= 256 and 0 <= seconds < 540, 'Invalid animation ' + clip)
    tracks = {}
    unresolved = []
    channels = [fields(d, sequence + i*12, 'HHII') for i in range(count)]
    tags = [key & 0xffff if flags & 16 else NAMED_BONES.get(key) for flags, _, _, key in channels]
    tagged = Counter(tag for tag, (flags, n, _, _) in zip(tags, channels) if n and flags & 1)
    for i, (flags, n, at, key) in enumerate(channels):
        if not n or not flags & 1:
            continue
        bone = tags[i]
        layout = struct.Struct('<8e' if flags & 2 else '<5e')
        check(0 < at <= len(d)-n*layout.size, 'Truncated animation track')
        if bone is None or tagged[bone] != 1:
            # Keep attachment tracks and ambiguous source keys losslessly for later binding.
            label = f'{key:08x}' if bone is None else f'duplicate-{bone}'
            unresolved.append(f'{i}:{label}@{len(remainder)}')
            remainder.extend(struct.pack('<HHI', flags, n, key))
            remainder.extend(d[at:at+n*layout.size])
            continue
        check(bone not in tracks and bone >= 0, 'Invalid bone ID in ' + clip)
        elapsed = 0
        frames = []
        for j in range(n):
            frame = layout.unpack_from(d, at + j*layout.size)
            norm = math.hypot(*frame[:4])
            check(norm > 0 and frame[4] >= 0, 'Invalid key in ' + clip)
            elapsed += frame[4]
            frames.append((round(elapsed*60), tuple(v/norm for v in frame[:4]), frame[5:]))
        tracks[bone] = frames
    # LCS weights both thighs under Spine. The SA skeleton parents them to Pelvis.
    if 2 in tracks:
        spine = rotation_sampler(tracks[2])
        for bone in (41, 51):
            if bone not in tracks:
                continue
            thigh = rotation_sampler(tracks[bone])
            translated = tracks[2][0][2] or tracks[bone][0][2]
            parent = position_sampler(tracks[2], bind[2])
            child = position_sampler(tracks[bone], bind[bone])
            frames = []
            for tick in range(round(seconds*60)+1):
                rotation = spine(tick)
                point = transform(rotation, parent(tick), child(tick)) if translated else ()
                frames.append((tick, multiply(rotation, thigh(tick)), point))
            tracks[bone] = frames
    return clip, tracks, unresolved


def animations(disc, out, decoder):
    from vcs_traffic_animations import write_ifp
    from tools.Installer.lcs_skin import adapt_pedestrian
    player = next(e for e in disc.entries if e.kind == 'extra' and e.label == 'player')
    _, bind = adapt_pedestrian(decode(decoder, out.parent, player, player.read(disc.archive)))
    g = disc.game
    trees, blocks, total, count = fields(g, u32(g, 128), '4I')
    folder = out/'anim/blocks'
    folder.mkdir(parents=True, exist_ok=True)
    rows = [('block', 'name', 'id', 'clip', 'tracks', 'unresolvedSequences')]
    remainder = bytearray()
    for index in range(count):
        raw, first, n = fields(g, blocks + index*40, '20s8x2I')
        block = name(raw)
        check(first+n <= total, 'Invalid LCS animation group')
        if ('anim', index) in disc.lookup:
            data = disc.asset('anim', index)
            offsets = fields(data, 32, f'{n}I')
        else:
            data = g
            offsets = [trees + 36*i for i in range(first, first+n)]
        clips = {}
        for j, tree in enumerate(offsets):
            clip, tracks, unresolved = animation(data, tree, remainder, bind)
            check(clip not in clips, 'Duplicate animation name')
            if tracks:
                clips[clip] = tracks
            rows.append((index, block, first+j, clip, len(tracks), ','.join(map(str, unresolved))))
        if clips:
            (folder/f'lc{index}.ifp').write_bytes(write_ifp(clips, block.encode('ascii')))
    check(len(rows) == total+1, 'Incomplete LCS animation directory')
    write_rows(out/'anim/blocks.tsv', rows)
    if remainder:
        (out/'anim/unbound.bin').write_bytes(remainder)


def scenes(disc, out):
    directory = disc.small('ANIM/CUTS.DIR')
    bank = disc.small('ANIM/CUTS.IMG', 64 << 20)
    entries = {}
    end = 0
    rows = []
    for start, count, raw in struct.iter_unpack('<II24s', directory):
        key = name(raw).lower()
        scene, ext = key.split('.')
        check(key not in entries and start == end and count and (start+count)*2048 <= len(bank), 'Bad CUTS.DIR')
        end += count
        data = bank[start*2048:end*2048]
        if ext == 'ifp':
            check(data[:4] == b'ANPK' and u32(data, 4)+8 <= len(data), 'Invalid cutscene IFP')
        elif ext == 'dat':
            check(data.split(b',', 1)[0].isdigit(), 'Invalid cutscene camera')
        else:
            check(ext == 'cut' and data.startswith(b'info'), 'Invalid scene data')
        entries[key] = scene
        rows.append((scene, ext, start, count))
    check(all(scene+'.'+kind in entries for scene in entries.values() for kind in ('cut', 'ifp', 'dat')),
          'Incomplete scene triplet')
    (out/'anim/cuts.dir').write_bytes(directory)
    (out/'anim/cuts.img').write_bytes(bank)
    write_rows(out/'anim/scenes.tsv', rows)


def particles(disc, out):
    from leeds import raster
    from renderware import txd, txd_texture

    slots = [i for i in range(disc.texture_count) if disc.texture_name(i) == 'particle']
    check(len(slots) == 1, 'Missing resident particle dictionary')
    game = disc.game
    head = u32(game, disc.textures + 28*slots[0]) + 8
    link = u32(game, head)
    images = {}
    while link != head:
        check(8 <= link <= len(game)-40 and u32(game, link-4) == head-8, 'Invalid LCS particle link')
        key = name(game[link+8:link+40])
        ptr = u32(game, link-8)
        check(8 <= ptr <= len(game)-8 and key not in images and len(images) < 117, 'Bad LCS particle raster')
        images[key] = txd_texture(key, raster(game, ptr-8, 0))
        link = u32(game, link)
    check(len(images) == 117 and {'gameleaf01_64', 'gameleaf02_64', 'newspaper01_64',
                                 'newspaper02_64'} <= images.keys(), 'Incomplete LCS particle bank')
    (out/'models').mkdir()
    (out/'models/lcparticle.txd').write_bytes(txd(list(images.values())))


def textures(disc, out, decoder):
    folder = out/'txd'
    folder.mkdir(exist_ok=True)
    for key, start, size in members(disc, 'SPLASH'):
        check(size < 4 << 20, 'Oversized splash texture')
        data = disc.read(start, size)
        check(data[:4] == b'xet\0', 'Invalid splash ' + key)
        path = folder / (key.split('.')[0].lower()+'.txd')
        path.write_bytes(decode(decoder, out.parent, Entry('tex', start, key, 0, 0), data))
    for ptr, label in ((212, 'menu'), (220, 'fonts')):
        data = zlib.decompress(disc.game[u32(disc.game, ptr):])
        check(data[:4] == b'xet\0' and u32(data, 8) == len(data), 'Invalid UI textures')
        (folder/(label+'.txd')).write_bytes(decode(decoder, out.parent, Entry('tex', ptr, label, 0, 0), data))


def radar(level, tiles, rows):
    # The LVZ stores each 32-byte dictionary header apart from the IMG payload.
    count, table = fields(level.data, 0x338, 'II')
    for i in range(count):
        header = level.data[table+i*32:table+i*32+32]
        size, start = fields(header, 8, 'I12xI')
        check(header[:4] == b'xet\0' and size in (64, 8440) and start+size-32 <= len(level.archive),
              'Invalid radar dictionary')
        data = header + level.archive[start:start+size-32]
        label = ''
        if size != 64:
            node = u32(data, 40)
            label = name(fields(data, node+8, '32s')[0])
            check(re.fullmatch('radar[0-9]{2}', label), 'Invalid LCS radar name')
            check(tiles.setdefault(label, data)[64:0x2080] == data[64:0x2080], 'Conflicting radar tiles')
        rows.append((level.region, i, start, size, label))


def write_radar(out, tiles, rows, decoder):
    from renderware import img
    members = []
    for i, (label, raw) in enumerate(sorted(tiles.items())):
        data = decode(decoder, out.parent, Entry('tex', i, label, 0, 0), raw)
        check(name(data[60:92]) == label and fields(data, 132, 'HH') == (128, 128), 'Bad radar texture')
        members.append((label+'.txd', data))
    img(out/'models/radar.img', members)
    write_rows(out/'data/radar.tsv', [('region', 'index', 'offset', 'bytes', 'tile'), *rows])


def radar_grid(tiles):
    # Both games use 500-unit squares, numbered from the north-west corner.
    # SLUS-21423 omits water tile 04. Its neighbours 03 and 05 are identical.
    check(set(tiles) == {f'radar{i:02}.txd' for i in range(64) if i != 4}, 'Unexpected LCS radar grid')
    water = tiles['radar03.txd']
    check(water[144:144+65536] == b'\xff\xff\xff\0' * 16384, 'Expected a water tile')
    for i in range(144):
        x, y = i % 12 - 2, i // 12 - 2
        source = y*8+x if 0 <= x < 8 and 0 <= y < 8 else -1
        tile = tiles.get(f'radar{source:02}.txd', water)
        key = f'radar{i:02}'
        check(fields(tile, 132, 'HH') == (128, 128) and u32(tile, 140) == 65536, 'Bad LCS radar raster')
        yield key+'.txd', tile[:60] + key.encode('ascii').ljust(32, b'\0') + tile[92:]


def radar_assets(disc, work, out):
    from leeds import raster
    from renderware import img, txd, txd_texture
    from tools.Installer.models import archive_members

    (out/'models').mkdir()
    (out/'data').mkdir()
    tiles = archive_members(work/'world/models/radar.img', trim=True)
    img(out/'models/radar.img', list(radar_grid(tiles)))

    game = disc.game
    slot, = [i for i in range(disc.texture_count) if disc.texture_name(i) == 'hud']
    head = u32(game, disc.textures + 28*slot) + 8
    link = u32(game, head)
    images = {}
    while link != head:
        check(8 <= link <= len(game)-40 and u32(game, link-4) == head-8, 'Invalid LCS HUD link')
        key = name(game[link+8:link+40]).lower()
        ptr = u32(game, link-8)
        check(8 <= ptr <= len(game)-8 and key not in images and len(images) < 60, 'Bad LCS HUD raster')
        images[key] = ptr
        link = u32(game, link)

    gxt = disc.small('TEXT/ENGLISH.GXT')
    start = u32(gxt, 16) + 8
    end = start + u32(gxt, start-4)
    check(gxt[end:end+4] == b'TDAT', 'Invalid LCS main text table')
    labels = {}
    for pos in range(start, end, 12):
        offset, key = fields(gxt, pos, 'I8s')
        if key.startswith(b'LG_'):
            text = gxt[end+8+offset:end+8+offset+256].decode('utf-16le', errors='replace')
            labels[name(key)] = text.split('\0', 1)[0]
    legends = {1: 1, 16: 13, 19: 16, 27: 22, 30: 25, 45: 53}
    legends.update({i: i+7 for i in range(31, 43)})
    # Use the US executable's SetTexture calls. IDs 54..61 are animated
    # pause arrows. SA draws its own waypoint and pause-map cursor.
    exe = disc.small('SLUS_214.23')
    textures, rows = [], []
    for i in range(1, 54):
        high, obj, addr, call, low = fields(exe, 0x1656c+(i-1)*20, '5I')
        check(high >> 16 == 0x3c05 and obj == 0x3c04003e and addr == 0x24849470 + i*8 and
              call == 0x0c0c829e and low >> 16 == 0x24a5, 'Invalid LCS radar sprite binding')
        offset = ((high & 65535) << 16) + ((low & 65535) ^ 32768) - 32768 - 0xff000
        key = name(fields(exe, offset, '32s')[0]).lower()
        if key in images:
            textures.append(txd_texture(key, raster(game, images[key]-8, 0)))
        rows.append((i, key, int(key in images), labels[f'LG_{legends[i]:02}'] if i in legends else ''))
    check(len(textures) == 36, 'Incomplete LCS radar sprite set')
    (out/'models/lcsicons.txd').write_bytes(txd(textures))
    write_rows(out/'data/lcsicons.tsv', rows)


def audio(disc, out):
    folder = out/'audio'
    rows = [('group', 'name', 'source', 'bytes')]
    for kind in ('MUSIC', 'CUTSCENE', 'NEWS'):
        target = folder/kind.lower()
        target.mkdir(exist_ok=True, parents=True)
        for key, offset, length in members(disc, 'AUDIO/'+kind):
            check(key.endswith('.VB') and 0 < length <= 128 << 20 and not length % 16, 'Invalid VB stream')
            (target/key.lower()).write_bytes(disc.read(offset, length))
            rows.append((kind, key, offset, length))
    write_rows(folder/'streams.tsv', rows)
    banks = folder/'sfx'
    banks.mkdir(exist_ok=True)
    samples = [('bank', 'sample', 'offset', 'bytes', 'rate', 'encoding')]
    for bank in range(67):
        member = f'AUDIO/SET{bank//10}/SFX{bank}_PS.'
        table = disc.small(member+'SDT')
        data = disc.small(member+'RAW', 80 << 20)
        for i, (offset, size, rate) in enumerate(struct.iter_unpack('<III', table)):
            check(size and offset+size <= len(data), 'Invalid SFX range')
            vag = data[offset:offset+4] == b'VAGp'
            if vag:
                check(struct.unpack_from('>II', data, offset+12) == (size-48, rate), 'Invalid VAG sample')
            samples.append((bank, i, offset, size, rate if vag else '', 'vag' if vag else 'unresolved'))
        (banks/f'bank{bank}.raw').write_bytes(data)
        (banks/f'bank{bank}.sdt').write_bytes(table)
    write_rows(folder/'samples.tsv', samples)
