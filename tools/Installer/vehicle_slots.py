"""Register VCS vehicles beside stock SA without editing either source archive."""
import argparse
from pathlib import Path
import re
import shutil
import struct
from tempfile import TemporaryDirectory

from tools.Installer.model_names import directory, ENTRY
from tools.Installer.model_slots import EXTENDED_END, EXTENDED_START

OUTPUTS = ('data/slots/default.dat', 'data/slots/vehicles.ide', 'data/slots/models.tsv',
           'data/slots/host.dir', 'models/slots/gta3.img', 'models/slots/baxter.img')


def rider_bank(data):
    # Keep all original associations intact. SA positions the driver's clump at
    # ped_frontseat, so the extra rider tracks need a saddle-relative origin.
    from tools.Assets.ped_skeleton import anim_records, tracks
    bank = bytearray(data[:8 + struct.unpack_from('<I', data, 4)[0]])
    motions = dict(anim_records(bank))
    for index, name in [(208, 'js_on_l'), (209, 'js_on_r'), (212, 'js_off_l'), (213, 'js_off_r')]:
        clip = bytearray(motions[f'v{index}'])
        clip[:24] = name.encode().ljust(24, b'\0')
        bones = tracks(clip)
        root = bones[0]
        seat = root[-1 if index < 210 else 0, 5:].copy()
        root[:, 5:] -= seat
        if index & 1:
            # Mirror in the actor's sagittal plane. Limb pairs have opposite tags.
            root[:, 5] *= -1
            root[:, :2] = -root[:, [1, 0]]
            root[:, 2:4] = root[:, [3, 2]]
            cursor = 36
            for tag, keys in bones.items():
                if tag // 10 in (2, 3, 4, 5):
                    other = tag + (10 if tag // 10 in (2, 4) else -10)
                    struct.pack_into('<I', clip, cursor + 32, other)
                if tag == 1:
                    keys[:, :4] = keys[:, [3, 2, 1, 0]]
                    keys[:, [0, 3]] *= -1
                elif tag not in (0, 8):
                    keys[:, :2] *= -1
                cursor += 36 + keys.nbytes
        bank.extend(clip)
    struct.pack_into('<I', bank, 4, len(bank) - 8)
    struct.pack_into('<I', bank, 32, len(motions) + 4)
    return bank


def rider_image(root, lines, stage):
    host = root.parents[1]
    target = 'IMG ' + str((root / OUTPUTS[5]).relative_to(host)).upper()
    if target in lines:
        if not (root / OUTPUTS[5]).is_file():
            raise ValueError('Missing generated rider archive')
        return lines
    if len(target[4:]) > 38:
        raise ValueError('Rider archive name too long')
    old, = [line for line in lines if line.startswith('IMG ') and line.upper().endswith('\\BAXTER.IMG')]
    path = (host / old[4:]).resolve(strict=True)
    if not path.is_relative_to(root):
        raise ValueError('Expected package-owned rider archive')
    output = stage / OUTPUTS[5]
    output.parent.mkdir(parents=True, exist_ok=True)
    with path.open('rb') as source, output.open('wb') as stream:
        entries = directory(source)
        stream.write(struct.pack('<4sI', b'VER2', len(entries)))
        stream.seek(((8 + ENTRY.size * len(entries) + 2047) // 2048) * 2048)
        updated = 0
        for i, (sector, size, flags, name) in enumerate(entries):
            source.seek(sector * 2048)
            data = source.read(size * 2048)
            if flags or len(data) != size * 2048:
                raise ValueError('Invalid animation archive')
            if name == 'vcposes.ifp':
                updated += 1
                data = rider_bank(data)
            start = stream.tell()
            stream.write(data)
            stream.write(bytes(-len(data) % 2048))
            end = stream.tell()
            stream.seek(8 + i * ENTRY.size)
            stream.write(ENTRY.pack(start // 2048, (end-start) // 2048, 0, name.encode()))
            stream.seek(end)
        if updated != 1:
            raise ValueError('Expected one vcposes bank')
    return [target if line == old else line for line in lines]


def bind_vehicle_collisions(path, stage):
    """Attach the ASI's COL3 records to the staged VCS clumps."""
    from tools.Assets.vehicle_rw import chunks, children
    seen = set()
    with path.open('r+b') as stream:
        for sector, size, _, name in directory(stream):
            if not re.fullmatch(r'vs\d+\.dff', name):
                continue
            stream.seek(sector * 2048)
            data = stream.read(size * 2048)
            end = 12 + struct.unpack_from('<I', data, 4)[0]
            extension = list(chunks(data, 12, end))[-1]
            start, finish = next((s, e) for k, s, e in children(data, extension) if k == 0x253f2fa)
            col = (stage / 'vehicle-cols' / (name[:-4] + '.col')).read_bytes()
            if len(col) != finish - start:
                raise ValueError('Unexpected VCS collision size for ' + name)
            stream.seek(sector * 2048 + start)
            stream.write(col)
            seen.add(int(name[2:-4]))
    if seen != set(range(170, 281)):
        raise ValueError('Missing vehicle collision models')


def plan(root, lines, stage):
    host = root.parents[1]
    prefix = str(root.relative_to(host)).upper() + '\\'
    def local(name):
        return prefix + name.upper().replace('/', '\\')
    def role(key):
        row, = [line for line in lines if line.startswith('#STORIES ' + key + ' ')]
        return row.split()[-1]
    bases = '#STORIES VEHICLE_BASES ' + local('data/models.tsv')
    if role('MODEL_TABLE') == local('data/full/models.tsv'):
        return lines
    if role('MODEL_TABLE') == local(OUTPUTS[2]):
        if not all((root / name).is_file() for name in OUTPUTS[:5]):
            raise ValueError('Missing vehicle slot files')
        return rider_image(root, lines if bases in lines else [lines[0], bases, *lines[1:]], stage)
    default = role('DEFAULT')
    base = stage / (host / default).relative_to(root)
    defaults = (base if base.exists() else host / default).read_text('ascii')
    roster = (root / 'data/models.tsv').read_text('ascii').splitlines()
    bindings = {int(slot): int(source) for source, slot, kind in map(str.split, roster) if kind == 'vehicle'}
    if len(bindings) != 111 or len(set(bindings.values())) != len(bindings):
        raise ValueError('Incomplete VCS vehicle roster')
    stock = (host / 'data/vehicles.ide').read_text('latin1')
    donors = {int(m[1]): m[2].lower() for m in re.finditer(r'^\s*(\d+),\s*([^,\s]+)', stock, re.M)}
    extra = []
    aliases = {}
    slots = {}
    # Reserve a stable band above the generated map IDs. CModelBindings also
    # rejects duplicate active definitions before the engine loads the IDE.
    for line in (root / 'data/vehicles.ide').read_text('latin1').splitlines():
        fields = [v.strip() for v in line.split(',')]
        if not fields[0].isdigit() or int(fields[0]) not in bindings:
            continue
        donor = int(fields[0])
        source = bindings[donor]
        if donors.get(donor) != fields[1].lower():
            raise ValueError(f'Unexpected vehicle donor {donor}')
        slot = EXTENDED_START + 2000 + source
        if slot >= EXTENDED_END or donor in slots:
            raise ValueError('Invalid vehicle slot')
        slots[donor] = slot
        key = f'vs{source}'
        aliases[fields[1].lower() + '.dff'] = key + '.dff'
        fields[:2] = [str(slot), key]
        extra.append(','.join(fields))
    if len(extra) != len(bindings) or len(aliases) != len(bindings):
        raise ValueError('Incomplete vehicle definitions')
    out = [stage / name for name in OUTPUTS]
    for path in out:
        path.parent.mkdir(parents=True, exist_ok=True)
    vehicle_line = 'IDE ' + local('data/vehicles.ide')
    if defaults.count(vehicle_line) != 1:
        raise ValueError('Unknown default vehicle list')
    out[0].write_text(defaults.replace(vehicle_line, 'IDE DATA\\VEHICLES.IDE\nIDE ' + local(OUTPUTS[1])), 'ascii')
    out[1].write_text('cars\n' + '\n'.join(extra) + '\nend\n', 'ascii')
    out[2].write_text(''.join(f'{source} {slots[int(slot)] if kind == "vehicle" else slot} {kind}\n'
                              for source, slot, kind in map(str.split, roster)), 'ascii')
    with (host / 'models/gta3.img').open('rb') as f:
        original = directory(f)
    index = bytearray((host / role('HOST_GTA3_INDEX')).read_bytes())
    if len(index) != 8 + ENTRY.size * len(original):
        raise ValueError('Host directory differs from the installation')
    restored = set()
    for i, (sector, count, flags, name) in enumerate(original):
        if name in aliases:
            pos = 8 + i * ENTRY.size
            if ENTRY.unpack_from(index, pos)[:3] != (sector, count, flags):
                raise ValueError('Host vehicle index mismatch')
            ENTRY.pack_into(index, pos, sector, count, flags, name.encode())
            restored.add(name)
    if restored != aliases.keys():
        raise ValueError('Stock vehicle missing')
    out[3].write_bytes(index)
    # Clump frame names are functional components. Only rename the IMG key.
    shutil.copyfile(root / 'models/gta3.img', out[4])
    with out[4].open('r+b') as stream:
        members = directory(stream)
        if set(aliases.values()) & {entry[3] for entry in members}:
            raise ValueError('Duplicate Stories vehicle name')
        for i, (_, _, _, name) in enumerate(members):
            if name in aliases:
                stream.seek(8 + i * ENTRY.size + 8)
                stream.write(aliases.pop(name).encode().ljust(24, b'\0'))
    if aliases:
        raise ValueError('Converted vehicle missing')
    bind_vehicle_collisions(out[4], stage)
    result = [lines[0], bases, *lines[1:]]
    for i, old in ((0, '#STORIES DEFAULT ' + default),
                   (2, '#STORIES MODEL_TABLE ' + local('data/models.tsv')),
                   (3, '#STORIES HOST_GTA3_INDEX ' + role('HOST_GTA3_INDEX')),
                   (4, 'IMG ' + local('models/gta3.img'))):
        if i == 4 and len(local(OUTPUTS[i])) > 38:
            raise ValueError('Vehicle archive name too long')
        result[result.index(old)] = old.rsplit(' ', 1)[0] + ' ' + local(OUTPUTS[i])
    return rider_image(root, result, stage)


def upgrade(root):
    from tools.Installer.sa_package import digest
    root = root.resolve(strict=True)
    live = root / 'data/gta.dat'
    original = live.read_bytes()
    lines = original.decode('ascii').splitlines()
    if lines[0] != '#STORIES GAME VCS':
        raise ValueError('Expected VCS')
    with TemporaryDirectory(dir=root) as folder:
        stage = Path(folder)
        result = plan(root, lines, stage)
        generated = [item for item in OUTPUTS if (stage / item).is_file()]
        if lines == result:
            return
        for name in generated:
            target = root / name
            if target.exists() and digest(target) != digest(stage / name):
                raise ValueError(f'Custom file preserved in {target}')
        for name in generated:
            target = root / name
            target.parent.mkdir(parents=True, exist_ok=True)
            if not target.exists():
                (stage / name).replace(target)
        if original != live.read_bytes():
            raise ValueError('Manifest changed during vehicle conversion')
        pending = stage / 'gta.dat'
        pending.write_text('\n'.join(result) + '\n', 'ascii')
        pending.replace(live)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('package', type=Path)
    upgrade(parser.parse_args().package)
