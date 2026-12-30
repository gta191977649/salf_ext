"""Build a joint Stories name table and bind unambiguous PS2 world models."""
from collections import Counter, defaultdict
from pathlib import Path
import re
import struct
import sys
import zlib

from tools.Assets.disc import Disc, sha, u32

SOURCE = Path(__file__).resolve().parents[3] / 'librwgta/tools/storiesconv'
INPUTS = [SOURCE / name for name in ('hashes.inc', 'vcs_hashes.inc')]
TABLE = 'stories-names.tsv'
DTZ = {
    'VCS': ('PS2/GAME.DTZ', '570a7504048e8a0187b04b20fec63fc57c404c74b84e7d3ee19df8daab1a365b'),
    'LCS': ('CHK/PS2/GAME.DTZ', 'a9883c45f9d829c1828f34876fe9b197648466f0155528abaa050700da001f4d'),
}
ROW = re.compile(r'^\s*(\d+),\s*([^,\s]+),', re.M)
ENTRY = struct.Struct('<IHH24s')


def combine():
    hits = defaultdict(set)
    for path in INPUTS:
        text = re.sub(r'//[^\n]*|/\*.*?\*/', '', path.read_text('latin1'), flags=re.S)
        for key, name in re.findall(r'\{\s*(0x[\da-fA-F]+)\s*,\s*"([^"]+)"', text):
            key = int(key, 16)
            if name.isascii() and key and key == zlib.crc32(name.upper().encode()) ^ 0xffffffff:
                hits[key].add(name.lower())
    return {key: next(iter(names)) for key, names in hits.items() if len(names) == 1 and 'null' not in names}


def export(folder):
    path = folder / TABLE
    path.write_text(''.join(f'{key:08x}\t{name}\n' for key, name in sorted(combine().items())), 'ascii')
    return path


def lookup():
    if not hasattr(sys, '_MEIPASS'):
        return combine()
    lines = (Path(sys._MEIPASS) / TABLE).read_text('ascii').splitlines()
    return {int(row[:8], 16): row[9:] for row in lines}


def game_data(root, title):
    member, expected = DTZ[title]
    for image in root.glob('*.iso'):
        try:
            disc = Disc(image)
            boot = disc.file('SYSTEM.CNF')
        except (ValueError, OSError):
            continue
        if (b'SLUS_215.90' if title == 'VCS' else b'SLUS_214.23') not in boot:
            continue
        data = disc.file(member)
        if sha(data) != expected:
            raise ValueError(f'Unexpected {title} GAME.DTZ')
        return zlib.decompress(data)
    return None


def model_keys(root, title):
    data = game_data(root, title)
    if not data:
        return {}
    count, table = struct.unpack_from('<II', data, 56)
    pointers = struct.unpack_from(f'<{count}I', data, table)
    return {i: u32(data, ptr + 8) for i, ptr in enumerate(pointers) if ptr}


def directory(stream):
    magic, count = struct.unpack('<4sI', stream.read(8))
    if magic != b'VER2' or count > 100000:
        raise ValueError(f'Invalid IMG directory in {stream.name}')
    return [(offset, size, extra, name.split(b'\0')[0].decode('ascii').lower())
            for offset, size, extra, name in ENTRY.iter_unpack(stream.read(count * ENTRY.size))]


def bind(root, title, ide, lists, archive):
    reserved = set()
    for path in [*root.glob('.install/host/*.dir'), *root.glob('models/*.img')]:
        if path.name.lower() == 'world.img':
            continue
        with path.open('rb') as stream:
            stems = {name[:-4] for *_, name in directory(stream) if name.endswith('.dff')}
            reserved.update(stems)
            if path == archive:
                available = stems
    for line in lists.splitlines():
        if line.startswith('IDE '):
            text = (root.parents[1] / line[4:].strip()).read_text('latin1')
            reserved.update(name.lower() for _, name in ROW.findall(text))
    keys, names = model_keys(root, title), lookup()
    rows = []
    for slot, old in ROW.findall(ide):
        match = re.fullmatch(r'(vcw|vca|lcp|lcm|lcb)(\d+)(_\w+)?', old)
        if not match:
            continue
        kind, number, suffix = match.groups()
        source = int(number) if kind != 'lcb' else -1
        key = keys.get(source, 0)
        rows.append((int(slot), old, kind, source, key, names.get(key, ''), suffix))
    counts = Counter(row[3] for row in rows if row[2] != "lcm")
    candidates = Counter(row[5] for row in rows if row[2] != "lcm")
    aliases, bindings = {}, []
    for slot, old, kind, source, key, name, suffix in rows:
        if (old in available and not suffix and counts[source] == candidates[name] == 1 and
                name not in reserved and re.fullmatch('[a-z0-9_]{1,19}', name) and
                not name.endswith(('_nt', '_dy', '_vlo', '_dam')) and not re.search(r'_l\d$', name)):
            aliases[old] = name
            reserved.add(name)
        role = 'map'
        if kind == 'vcw' and not suffix:
            role = 'canonical'
        elif kind == 'lcm':
            role = 'object'
        bindings.append(f'{role}\t{source}\t{slot}\t{old}\t{aliases.get(old, old)}\t{key:08x}\t{name or "-"}\n')
    if not bindings:
        raise ValueError('No model bindings')
    return aliases, ''.join(bindings)


def rename_text(text, aliases):
    return ROW.sub(lambda m: m[0][:m.start(2)-m.start()] + aliases.get(m[2], m[2]) + ',', text)


def rename_frame(data, old, new):
    # Converted single-frame clump, frame list, extension and Rockstar node-name plugin.
    if ([u32(data, pos) for pos in (0, 36, 120, 132)] != [16, 14, 3, 0x253f2fe] or
            data[144:144+u32(data, 136)] != old.encode()):
        raise ValueError(f'Unexpected RenderWare frame for {old}')
    end = u32(data, 4) + 12
    if end > len(data):
        raise ValueError(f'Truncated clump for {old}')
    data = bytearray(data[:end])
    data[144:144+len(old)] = new.encode()
    for pos in (4, 40, 124, 136):
        struct.pack_into('<I', data, pos, u32(data, pos) + len(new) - len(old))
    return data


def rename_collisions(data, aliases):
    data = bytearray(data)
    pos = 0
    while pos + 8 <= len(data) and data[pos:pos+4] != bytes(4):
        end = pos + 8 + u32(data, pos + 4)
        if data[pos:pos+4] != b'COL3' or end > len(data) or end < pos + 32:
            raise ValueError('Invalid COL3 record')
        name = data[pos+8:pos+30].split(b'\0')[0].decode().lower()
        if name in aliases:
            data[pos+8:pos+30] = aliases[name].encode().ljust(22, b'\0')
        pos = end
    return data


def rewrite_img(source, target, aliases, *, combine_collisions=False, extras=None, transform=None):
    with source.open('rb') as src, target.open('xb') as dst:
        rows = directory(src)
        combined = bytearray()
        if combine_collisions:
            # SA has 255 collision slots, including generic and 251 stock packs.
            # Keep one world slot plus the two VCS auxiliary packs.
            chunks = [row for row in rows if row[3].endswith('.col')]
            rows = [row for row in rows if not row[3].endswith('.col')]
            for offset, size, extra, name in chunks:
                src.seek(offset * 2048)
                data = src.read(size * 2048)
                if not size or extra or len(data) != size * 2048:
                    raise ValueError(f'Invalid IMG entry {name}')
                pos = 0
                while data[pos:pos+4] == b'COL3':
                    pos += 8 + u32(data, pos + 4)
                if not pos or pos > len(data) or any(data[pos:]):
                    raise ValueError(f'Invalid COL3 pack {name}')
                combined.extend(data[:pos])
            if not combined:
                raise ValueError('Missing world collisions')
            combined.extend(bytes(-len(combined) % 2048))
            rows.append((0, len(combined)//2048, 0, chunks[0][3]))
        index = bytearray(struct.pack('<4sI', b'VER2', len(rows) + len(extras or {})))
        dst.seek(((8 + (len(rows) + len(extras or {}))*32 + 2047)//2048)*2048)
        for offset, size, extra, name in rows:
            src.seek(offset * 2048)
            data = combined if combine_collisions and name.endswith('.col') else src.read(size * 2048)
            if len(data) != size * 2048 or extra or not size:
                raise ValueError(f'Invalid IMG entry {name}')
            if transform:
                data = transform(name, data)
            if name.endswith('.dff') and name[:-4] in aliases:
                old = name[:-4]
                data = rename_frame(data, old, aliases[old])
                name = aliases[old] + '.dff'
            elif name.endswith('.col'):
                data = rename_collisions(data, aliases)
            index.extend(ENTRY.pack(dst.tell()//2048, (len(data)+2047)//2048, 0, name.encode()))
            dst.write(data)
            dst.write(bytes(-len(data) % 2048))
        for name, data in (extras or {}).items():
            if not data or len(data) % 2048 or len(name) > 23 or any(name == r[3] for r in rows):
                raise ValueError(f'Invalid extra IMG member {name}')
            index.extend(ENTRY.pack(dst.tell()//2048, len(data)//2048, 0, name.encode()))
            dst.write(data)
        dst.seek(0)
        dst.write(index)
