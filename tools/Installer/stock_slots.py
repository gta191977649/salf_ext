"""Publish SA model registrations alongside one Stories world. Never mount SA placements."""
import argparse
from pathlib import Path
import re
import shutil
from tempfile import TemporaryDirectory

from tools.Installer.model_names import directory, ENTRY, rename_text, rewrite_img
from tools.Installer.model_slots import definitions


def rows(path):
    for line in path.read_text('latin1').splitlines():
        fields = line.partition('#')[0].replace(',', ' ').split()
        if len(fields) > 2 and fields[0].isdigit():
            yield int(fields[0]), fields


def plan(root, lines, stage):
    host = root.parents[1]
    prefix = str(root.relative_to(host)).upper() + '\\'
    vcs = lines[0] == '#STORIES GAME VCS'
    if not vcs and lines[0] != '#STORIES GAME LCS':
        raise ValueError('Unknown Stories package')
    if any(line.startswith('#STORIES HOST_GTA3_INDEX ') and line.endswith(r'\FULL\GTA3.DIR') for line in lines):
        return lines
    result = list(lines)

    def resolve(key):
        value, = (line[len(key)+1:] for line in result if line.startswith(key + ' '))
        return value

    def source(value):
        path = host / value
        relative = path.relative_to(root)
        if not path.resolve().is_relative_to(root):
            raise ValueError('Expected package-owned resource')
        staged = stage / relative
        return staged if staged.exists() else path

    def output(name):
        path = stage / name
        path.parent.mkdir(parents=True, exist_ok=True)
        return path

    def local(name):
        return prefix + name.upper().replace('/', '\\')

    def replace(key, name):
        before = key + ' ' + resolve(key)
        result[result.index(before)] = key + ' ' + local(name)

    def image(name):
        value, = [line[4:] for line in result if line.startswith('IMG ' + prefix) and
                  line.endswith('\\' + name.upper() + '.IMG')]
        return value

    def move_image(old, new):
        if len(local(new)) > 38:
            raise ValueError('Archive name exceeds the SA limit')
        result[result.index('IMG ' + old)] = 'IMG ' + local(new)

    # Import the installed game's definition list only. IPL and navigation
    # data stay with the active title. Preserve its radar and path exclusions.
    stock = definitions(host, host)
    reserved = {row[1] for group in stock.values() for row in group}
    existing = {line.upper() for line in result}
    extra = []
    for line in (host/'data/gta.dat').read_text('latin1').splitlines():
        fields = line.partition('#')[0].split()
        if len(fields) == 2 and fields[0].upper() == 'IDE':
            line = 'IDE ' + fields[1]
            if line.upper() not in existing:
                extra.append(line)
                existing.add(line.upper())
    first = next(i for i, line in enumerate(result) if line.startswith('IDE '))
    result[first:first] = extra
    for role, archive in [('HOST_GTA3_INDEX', 'gta3'), ('HOST_INTERIOR_INDEX', 'gta_int')]:
        key = '#STORIES ' + role
        index = bytearray(source(resolve(key)).read_bytes())
        with (host/'models'/f'{archive}.img').open('rb') as stream:
            entries = directory(stream)
        if len(index) != 8 + ENTRY.size * len(entries):
            raise ValueError('Stock IMG directory size mismatch')
        for i, (sector, size, flags, name) in enumerate(entries):
            pos = 8 + i * ENTRY.size
            if ENTRY.unpack_from(index, pos)[:3] != (sector, size, flags):
                raise ValueError('Stock IMG offsets differ from the installation')
            if name.endswith('.dff'):
                reserved.add(name[:-4])
            if name.endswith(('.dff', '.col')):
                ENTRY.pack_into(index, pos, sector, size, flags, name.encode('ascii'))
        dest = f'data/full/{archive}.dir'
        output(dest).write_bytes(index)
        replace(key, dest)

    # World names were originally recovered without reserving excluded SA
    # entries. Retain script IDs and rename only colliding archive keys.
    aliases = {}
    key = '#STORIES MODEL_BINDINGS'
    data = source(resolve(key)).read_text('ascii').splitlines()
    bindings = []
    occupied = reserved | {line.split()[4] for line in data}
    for line in data:
        fields = line.split()
        stem = fields[4]
        if stem in reserved:
            if fields[3] in occupied or stem in aliases:
                raise ValueError(f'Ambiguous model name {stem}')
            aliases[stem] = fields[3]
            occupied.add(fields[3])
            fields[3], fields[4] = stem, fields[3]
        bindings.append('\t'.join(fields))
    # LCS objects are atomics. A held weapon needs an RpClump and its own
    # CWeaponModelInfo, even when it comes from the very same DFF.
    extras = {}
    if not vcs:
        sources = {int(line.split()[7]) for line in source(resolve('#STORIES WEAPONS')).read_text('ascii').splitlines()}
        sources.discard(-1)
        ide = next(line[4:] for line in result if line.startswith('IDE '+prefix) and line.endswith('\\WORLD.IDE'))
        txds = {fields[1]: fields[2] for _, fields in rows(source(ide))}
        objects = {int(row[1]): row for row in map(str.split, bindings) if row[0] == 'object'}
        records = []
        with source(image('gta3')).open('rb') as archive:
            offsets = {key: (sector, size) for sector, size, flags, key in directory(archive) if not flags}
            for model in sorted(sources):
                row = objects[model]
                stem = row[4]
                slot, key = 26000 + model, f'lw{model}'
                if slot in stock or key in occupied:
                    raise ValueError(f'Weapon model collision {model}')
                sector, size = offsets[stem + '.dff']
                archive.seek(sector * 2048)
                data = archive.read(size * 2048)
                if len(data) != size * 2048 or data[:4] != b'\x10\0\0\0':
                    raise ValueError(f'Invalid LCS weapon clump {model}')
                extras[key + '.dff'] = data
                records.append(f'{slot}, {key}, {txds[stem]}, null, 1, 50, 0')
                bindings.append('\t'.join(['weapon', str(model), str(slot), key, key, *row[5:]]))
        output('data/full/weap.ide').write_text('\n'.join(['weap', *records, 'end', '']), 'ascii')
        result.insert(result.index('IDE '+ide), 'IDE ' + local('data/full/weap.ide'))

    if aliases or vcs or extras:
        output('data/full/bindings.tsv').write_text('\n'.join(bindings)+'\n', 'ascii')
        replace('#STORIES MODEL_BINDINGS', 'data/full/bindings.tsv')
        old = image('world')
        rewrite_img(source(old), output('models/full/world.img'), aliases, combine_collisions=vcs, extras=extras)
        move_image(old, 'models/full/world.img')
        for i, line in enumerate(result):
            if not line.startswith(('IDE '+prefix, 'IPL '+prefix)):
                continue
            kind, path = line.split()
            if not (path.endswith('\\WORLD.IDE') or path.endswith('.IPL')):
                continue
            text = source(path).read_text('latin1')
            updated = rename_text(text, aliases)
            if text != updated:
                filename = 'data/full/' + Path(path).name.lower()
                output(filename).write_text(updated, 'latin1')
                result[i] = kind + ' ' + local(filename)

    if vcs:
        table = source(resolve('#STORIES MODEL_TABLE')).read_text('ascii').splitlines()
        if not any(int(row.split()[1]) >= 20000 and row.endswith(' vehicle') for row in table):
            raise ValueError('Install the vehicle slots first')
        default = source(resolve('#STORIES DEFAULT')).read_text('latin1')
        translated = {}
        weapons = {}
        for kind, file, base, count in [('ped', 'peds', 25000, 164), ('weapon', 'default', 26000, 38)]:
            original = 'IDE ' + local(f'data/{file}.ide')
            if default.count(original) != 1:
                raise ValueError(f'Missing {file}.ide in VCS defaults')
            section = 'peds' if kind == 'ped' else 'weap'
            selected = []
            for slot, fields in rows(source(original[4:])):
                stem = fields[1].lower()
                if kind == 'ped':
                    if not re.fullmatch(r'vcs\d+|office1[789]', stem):
                        continue
                else:
                    if not re.fullmatch(r'vcs\d+', fields[2].lower()):
                        continue
                    fields[1] = 'vw' + fields[2][3:]
                    weapons[stem+'.dff'] = fields[1]+'.dff'
                new = base + slot
                if new in stock or slot in translated:
                    raise ValueError('Duplicate source slot')
                translated[slot] = (new, kind)
                fields[0] = str(new)
                selected.append(', '.join(fields))
            if len(selected) != count:
                raise ValueError(f'Unexpected {kind} count {len(selected)}')
            filename = f'data/full/{section}.ide'
            output(filename).write_text('\n'.join([section, *selected, 'end', '']), 'ascii')
            default = default.replace(original, f'IDE DATA\\{file.upper()}.IDE\nIDE ' + local(filename))
        output('data/full/default.dat').write_text(default, 'latin1')
        replace('#STORIES DEFAULT', 'data/full/default.dat')
        active = []
        for model, value, kind in map(str.split, table):
            slot = int(value)
            if kind != 'vehicle':
                slot, actual = translated[slot]
                if actual != kind:
                    raise ValueError('Model category mismatch')
            active.append(f'{model} {slot} {kind}')
        output('data/full/models.tsv').write_text('\n'.join(active)+'\n', 'ascii')
        replace('#STORIES MODEL_TABLE', 'data/full/models.tsv')
        output('data/full/legacy.tsv').write_text(''.join(
            f'{old} {slot} {kind}\n' for old, (slot, kind) in sorted(translated.items())), 'ascii')
        result.insert(1, '#STORIES LEGACY_SLOTS ' + local('data/full/legacy.tsv'))
        old = image('gta3')
        target = output('models/full/gta3.img')
        shutil.copyfile(source(old), target)
        with target.open('r+b') as stream:
            entries = directory(stream)
            if {entry[3] for entry in entries} & set(weapons.values()):
                raise ValueError('Weapon name collision')
            for i, (_, _, _, name) in enumerate(entries):
                if name in weapons:
                    stream.seek(8 + i * ENTRY.size + 8)
                    stream.write(weapons.pop(name).encode('ascii').ljust(24, b'\0'))
        if weapons:
            raise ValueError('Missing VCS weapons')
        move_image(old, 'models/full/gta3.img')
    print(root.name, 'stock IDEs added', len(extra), 'world names isolated', len(aliases))
    return result


def upgrade(root):
    from tools.Installer.sa_package import digest
    root = root.resolve(strict=True)
    manifest = root / 'data/gta.dat'
    raw = manifest.read_bytes()
    lines = raw.decode('ascii').splitlines()
    with TemporaryDirectory(dir=root) as folder:
        stage = Path(folder)
        updated = plan(root, lines, stage)
        if updated == lines:
            return
        files = [(p, root / p.relative_to(stage)) for p in stage.rglob('*') if p.is_file()]
        for path, target in files:
            if not target.resolve().is_relative_to(root) or (target.exists() and digest(target) != digest(path)):
                raise ValueError(f'Custom resource preserved in {target}')
        for path, target in files:
            target.parent.mkdir(parents=True, exist_ok=True)
            if not target.exists():
                path.replace(target)
        if manifest.read_bytes() != raw:
            raise ValueError('Manifest changed while generating slots')
        pending = stage / 'gta.dat'
        pending.write_text('\n'.join(updated)+'\n', 'ascii')
        pending.replace(manifest)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('packages', nargs='+', type=Path)
    for package in parser.parse_args().packages:
        upgrade(package)
