"""Decode SLUS-21423 RSL model and texture streams with the LCS build of storiesconv."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import struct
import subprocess
import re
import tempfile

from tools.Assets.disc import check, u32
from tools.Installer.lcs_disc import fields, name


def normalize_txd(raw):
    """Clear unused X8 bytes so repeated D3D9 conversions have stable checksums."""
    from vcs_model_assets import chunks
    output = bytearray(raw)
    for kind, p, end in chunks(raw, 12, len(raw)):
        if kind != 21:
            continue
        fmt, width, height, depth, levels = fields(raw, p+88, 'IHHBB')
        check(u32(raw, p+12) == 9 and fmt in (21, 22) and depth == 32, 'Unexpected LCS texture format')
        cursor = p+100
        for _ in range(levels):
            size = u32(raw, cursor)
            cursor += 4
            check(size == width*height*4 and cursor+size <= end, 'Invalid native texture size')
            if fmt == 22:
                output[cursor+3:cursor+size:4] = b'\xff' * (width*height)
            cursor += size
            width, height = max(1, width//2), max(1, height//2)
    return bytes(output)


def decode(decoder, directory, entry, data):
    kind = 'txd' if entry.kind == 'tex' else 'dff'
    stem = f'{entry.kind}{entry.slot}'
    with tempfile.TemporaryDirectory(dir=directory) as tmp:
        src, dest = Path(tmp) / 'stream', Path(tmp) / ('converted.' + kind)
        src.write_bytes(data)
        result = subprocess.run([str(decoder), '-v', '36003', src.name, dest.name], cwd=tmp,
                                capture_output=True, timeout=45, creationflags=subprocess.CREATE_NO_WINDOW)
        check(not result.returncode and dest.is_file(), f'Cannot decode {stem}: {result.stderr[:120]!r}')
        raw = dest.read_bytes()
    check(len(raw) >= 24 and u32(raw, 0) == (22 if kind == 'txd' else 16) and
          u32(raw, 4) + 12 == len(raw), f'Invalid RenderWare chunk {stem}')
    return normalize_txd(raw) if kind == 'txd' else raw


def object_atomics(data, slot, first_damage):
    """Bind LCS L0 and its first damaged atomic to SA's normal and _dam frames."""
    from vcs_model_assets import chunks, rw_chunk
    result = bytearray()
    frames = {}
    retained = set()
    wanted = {b'object_L0': f'lcm{slot}'.encode()}
    if first_damage:
        wanted[f'object_L{first_damage}'.encode()] = f'lcm{slot}_dam'.encode()
    for kind, start, stop in chunks(data, 12, len(data)):
        body = data[start:stop]
        if kind == 1:
            body = struct.pack('<I', len(wanted)) + body[4:]
        elif kind == 14:
            head, *extensions = chunks(data, start, stop)
            check(head[0] == 1 and u32(data, head[1]) == len(extensions), 'Invalid LCS object frames')
            body = bytearray(data[start:head[2]])
            for index, (tag, a, b) in enumerate(extensions):
                plugins = bytearray()
                for plugin, p, q in chunks(data, a, b):
                    value = data[p:q]
                    if plugin == 0x253f2fe and value in wanted:
                        frames[index] = value
                        value = wanted[value]
                    plugins.extend(rw_chunk(plugin, value))
                body.extend(rw_chunk(tag, plugins))
        elif kind == 20:
            # A second intact LOD would overwrite the first in SA's atomic loader.
            tag, p, q = next(chunks(data, start, stop))
            check(tag == 1 and q-p >= 8, 'Invalid LCS object atomic')
            frame = u32(data, p)
            if frame not in frames:
                continue
            check(frames[frame] not in retained, 'Duplicate LCS object atomic')
            retained.add(frames[frame])
        result.extend(rw_chunk(kind, body))
    check(retained == wanted.keys(), f'Missing LCS object atomic {slot}')
    return rw_chunk(16, result)


def models(disc, out, decoder, report):
    from renderware import img
    from tools.Installer.lcs_skin import adapt_pedestrian
    decoder = decoder.resolve(strict=True)
    work = out.parent
    target = out / 'models'
    target.mkdir(parents=True, exist_ok=True)
    rows = ['type\tslot\tname\tclass\tmodelKey\ttextureSlot\ttextureName\tmember']
    entries = [e for e in disc.entries if e.kind in ('mdl', 'extra', 'tex')]
    items = []
    game = disc.game
    dictionaries = {disc.texture_name(e.slot).lower(): e.slot for e in entries if e.kind == 'tex'}
    with ThreadPoolExecutor(max_workers=4) as pool:
        jobs = [pool.submit(decode, decoder, work, e, e.read(disc.archive)) for e in entries]
        for index, (entry, job) in enumerate(zip(entries, jobs)):
            if not index % 100:
                report(f'Converting LCS model streams {index}/{len(entries)}')
            slot, label = entry.slot, entry.label
            kind, key, tx, texture = '', '', '', ''
            if entry.kind == 'tex':
                label = disc.texture_name(slot)
                member = f'lct{slot}.txd'
            elif entry.kind == 'mdl':
                pointer = disc.models[slot]
                check(pointer, f'Missing LCS model {slot}')
                kind = {1: 'object', 3: 'timed', 4: 'weapon', 6: 'vehicle', 7: 'ped'}[game[pointer+16]]
                key = f'{u32(game, pointer+8):08x}'
                tx = fields(game, pointer+30, 'h')[0]
                texture = disc.texture_name(tx) if tx >= 0 else ''
                member = f'lcm{slot}.dff'
            else:
                member = f'lce{slot}.dff'
                if label.lower() in dictionaries:
                    tx = dictionaries[label.lower()]
                    texture = disc.texture_name(tx)
                if re.fullmatch(r'player[0-9]*', label):
                    kind = 'player'
            raw = job.result()
            if kind in ('ped', 'player'):
                raw, _ = adapt_pedestrian(raw)
            elif kind == 'object' and game[pointer+52] > 1:
                raw = object_atomics(raw, slot, fields(game, pointer+54, 'H')[0] & 3)
            items.append((member, raw))
            rows.append('\t'.join(map(str, (entry.kind, slot, label, kind, key, tx, texture, member))))
    archive = target / 'gta3.img'
    img(archive, items)
    with archive.open('rb') as source:
        source.seek(8)
        (target / 'gta3.dir').write_bytes(source.read(len(items) * 32))
    (out / '.install').mkdir(exist_ok=True)
    (out / '.install/roster.tsv').write_text('\n'.join(rows) + '\n', encoding='ascii')


def vehicles(disc, out):
    """Keep the LCS handling ID domain and the original VC-style model flags."""
    g = disc.game
    palette = u32(g, 120) + 4
    colors = ['col', *[', '.join(map(str, g[i:i+3])) for i in range(palette, palette+1024, 4)], 'end', 'car']
    rows = ['id\tkey\ttype\twheelScale\twheelID\thandlingID\tdoors\tclass\tfrequency']
    handling = ['id\tmass\tturnMass\ttraction\tcollision\tdrive\tengine\tgears\tacceleration\tinertia\tmaxVelocity'
                '\tmaxAI\tmaxReverse\tbrake\tbias\tsteering\ttractionLoss\ttractionBias\tflags']
    for i in range(81):
        at = u32(g, 168) + 32 + i*240
        mass, turn, traction, damage, key = fields(g, at, '4fI')
        drive, engine, gears = fields(g, at+128, 'ccB')
        check(key == i and gears <= 5, f'Invalid LCS handling record {i}')
        fields_out = (i, mass, turn, traction, damage, drive.decode(), engine.decode(), gears,
                      *fields(g, at+132, '5f'), *fields(g, at+156, '2f'), *fields(g, at+168, '3f'),
                      f'{u32(g, at+208):08x}')
        handling.append('\t'.join(map(str, fields_out)))
    for i, at in enumerate(disc.models):
        if not at or g[at+16] != 6:
            continue
        key = name(g[at+46:at+54])
        chassis, scale, wheel, config, doors, category, frequency = fields(g, at+56, 'IfhhBb2xH')
        check(0 <= config < 81 and g[at+384] <= 8, f'Invalid LCS vehicle {i}')
        rows.append('\t'.join(map(str, (i, key, chassis, scale, wheel, config, doors, category, frequency))))
        pairs = [str(g[at+368+n+delta]) for n in range(g[at+384]) for delta in (0, 8)]
        if pairs:
            colors.append(', '.join([f'lcm{i}', *pairs]))
    colors.append('end')
    for filename, table in [('vehicles.tsv', rows), ('handling.tsv', handling), ('carcols.dat', colors)]:
        (out / filename).write_text('\n'.join(table) + '\n', encoding='ascii')
