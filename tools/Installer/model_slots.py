"""Allocate SALF model IDs for map resources without renumbering original script IDs."""
from pathlib import Path
import re
from tempfile import TemporaryDirectory

SECTIONS = {'objs', 'tobj', 'weap', 'cars', 'peds', 'hier', 'anim', 'tanims'}
EXTENDED_START = 20000
# SALF owns the last 185 entries of its 32,000-slot model table.
EXTENDED_END = 31815


def definitions(root, package):
    data = package / 'data'
    world = data / 'gta.dat'
    default = data / 'default.dat'
    for line in world.read_text('latin1').splitlines():
        if line.startswith('#STORIES DEFAULT '):
            default = root / line.split(None, 2)[2]
    models = {}
    for manifest in (default, world):
        for line in manifest.read_text('latin1').splitlines():
            fields = line.strip().split(None, 1)
            if not fields or fields[0].upper() != 'IDE':
                continue
            path = root / fields[1].strip()
            section = None
            for raw in path.read_text('latin1').splitlines():
                clean = raw.partition('#')[0].strip().lower()
                if clean in SECTIONS or clean == 'end':
                    section = None if clean == 'end' else clean
                    continue
                row = re.split(r'[\s,]+', clean)
                if section and row[0].isdigit() and len(row) >= 3:
                    slot = int(row[0])
                    models.setdefault(slot, set()).add((section, *row[1:]))
    return models


def plan(root, title, lines, stage):
    """Remap only conflicting Stories map models and their native references."""
    host = root.parents[1]
    stock = definitions(host, host)
    vcs = title == 'VCS'
    target = 'baxter.ide' if vcs else 'world.ide'
    columns = {'OBJECTS': 1} if vcs else {'MODEL_BINDINGS': 2, 'BUILDINGS': 3}
    files = {}
    selected = set()
    reserved = set(stock)
    for line in lines:
        parts = line.split()
        if len(parts) < 2:
            continue
        name = parts[-1]
        path = host / name
        kind = parts[0]
        role = parts[1] if kind == '#STORIES' else ''
        if kind not in ('IDE', 'IPL') and role not in columns:
            continue
        relative = path.relative_to(root) if path.is_relative_to(root) else None
        staged = stage / relative if relative else None
        data = (staged if staged and staged.exists() else path).read_text('latin1')
        if kind == 'IDE':
            ids = {int(i) for i in re.findall(r'^\s*(\d+)\s*,', data, re.M)}
            reserved.update(ids)
            if not relative or path.name.lower() != target:
                continue
            selected.update(ids.intersection(stock))
        elif not relative or (kind == 'IPL' and path.suffix.lower() != '.ipl'):
            continue
        files[name] = (role, data)
    if not selected:
        return lines
    available = [i for i in range(EXTENDED_START, EXTENDED_END) if i not in reserved]
    if len(available) < len(selected):
        raise ValueError('Insufficient extended model IDs')
    mapping = dict(zip(sorted(selected), available))
    replacements = {}
    generated = {}
    for name, (role, data) in files.items():
        column = columns.get(role, 0)
        pattern = re.compile(r'^([ \t]*(?:[^,\s]+[ \t,]+){' + str(column) + r'})(\d+)(?=[,\s]|$)', re.M)
        def replace(match):
            old = int(match[2])
            return match[1] + str(mapping[old]) if old in mapping else match[0]
        result = pattern.sub(replace, data)
        if result != data:
            relative = Path('data/maps/slots') / Path(name).name.lower()
            generated[relative] = result
            replacements[name] = str((root / relative).relative_to(host)).upper()
    if not any(path.name == target for path in generated):
        raise ValueError('Missing remapped IDE')
    for relative, data in generated.items():
        file = stage / relative
        file.parent.mkdir(parents=True, exist_ok=True)
        if file.exists() and file.read_text('latin1') != data:
            raise ValueError(f'Custom slot allocation preserved in {file}')
        if not file.exists():
            file.write_text(data, 'latin1')
    print(f'{title} relocated {len(mapping)} map models to {min(mapping.values())}..{max(mapping.values())}')
    return [line.rsplit(None, 1)[0] + ' ' + replacements[line.split()[-1]]
            if line.split() and line.split()[-1] in replacements else line for line in lines]


def upgrade_foliage(root):
    """Recover tree and palm flags on verified, generated legacy VCS world definitions."""
    import struct
    from hashlib import file_digest
    from tools.Assets.ide import flags_for_sa, PALM, TREE
    from tools.Installer.model_names import game_data, lookup, u32

    world = root / 'data/maps/world.ide'
    live = root / 'data/gta.dat'
    receipt = root / '.install/package.sha256'
    if not all(p.is_file() for p in (world, live, receipt)):
        return
    host = root.parents[1]
    directive = 'IDE ' + str(world.relative_to(host)).upper()
    original = live.read_bytes()
    lines = original.decode('ascii').splitlines()
    if lines.count(directive) != 1:
        return
    entries = receipt.read_text('ascii').splitlines()[1:]
    for relative in ('data/maps/world.ide', 'data/maps/models.tsv'):
        path = root / relative
        with path.open('rb') as stream:
            expected = file_digest(stream, 'sha256').hexdigest()
        if not any(line.split() == [expected, str(path.stat().st_size), relative] for line in entries):
            raise ValueError(f'Custom definitions preserved in {path}')
    data = game_data(root, 'VCS')
    if not data:
        return
    names = lookup()
    table = u32(data, 60)
    flags = {}
    for line in (root / 'data/maps/models.tsv').read_text('ascii').splitlines():
        _, model, slot, _, name, *_ = line.split()
        if not 0 <= int(model) < u32(data, 56):
            continue
        record = u32(data, table + 4 * int(model))
        if not record:
            continue
        source = names.get(u32(data, record + 8), '')
        raw, = struct.unpack_from('<H', data, record + 58)
        kind = flags_for_sa(raw, set(), source) & (TREE | PALM)
        if kind:
            flags[slot, name] = kind

    def update(match):
        current = int(match[4])
        kind = flags.get((match[2], match[3]))
        if not kind or current & (TREE | PALM):
            return match[0]
        return match[1] + str(current | kind)

    text = world.read_text('ascii')
    patched = re.sub(r'^((\d+), ([^,]+), [^,]+, [^,]+, )(\d+)', update, text, flags=re.M)
    if text == patched:
        return
    target = root / 'data/maps/slots/world.ide'
    if target.exists() and target.read_text('ascii') != patched:
        raise ValueError(f'Custom definitions preserved in {target}')
    target.parent.mkdir(exist_ok=True)
    with TemporaryDirectory(dir=root) as temp:
        if not target.exists():
            pending = Path(temp) / 'world.ide'
            pending.write_text(patched, 'ascii')
            pending.replace(target)
        lines[lines.index(directive)] = 'IDE ' + str(target.relative_to(host)).upper()
        pending = Path(temp) / 'gta.dat'
        pending.write_text('\n'.join(lines) + '\n', 'ascii')
        if live.read_bytes() != original:
            raise ValueError('Manifest changed during foliage update')
        pending.replace(live)


def upgrade(root):
    """Publish an extended slot manifest last. Keep original files and receipts intact."""
    root = root.resolve(strict=True)
    world = root / 'data/gta.dat'
    original = world.read_bytes()
    lines = original.decode('ascii').splitlines()
    stock = (root / '.install/stock.dat').read_text('ascii').splitlines()
    if not stock or stock[0] not in ('#STORIES GAME VCS', '#STORIES GAME LCS'):
        raise ValueError('Unknown Stories package')
    if any('\\MAPS\\SLOTS\\' in line.upper() or '\\MAPS\\PICK\\' in line.upper() for line in lines):
        return
    if [s for s in lines if not s.startswith('#STORIES WEAPONS ')] != [
            s for s in stock if not s.startswith('#STORIES WEAPONS ')]:
        raise ValueError(f'Custom manifest preserved in {world}')
    result = plan(root, stock[0].split()[-1], lines, root)
    if result == lines:
        return
    with TemporaryDirectory(dir=root) as folder:
        pending = Path(folder) / 'gta.dat'
        pending.write_text('\n'.join(result) + '\n', 'ascii')
        if world.read_bytes() != original:
            raise ValueError('The active manifest changed during allocation')
        pending.replace(world)


if __name__ == '__main__':
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('packages', type=Path, nargs='+')
    for package in parser.parse_args().packages:
        upgrade(package)
        if (package / '.install/stock.dat').read_bytes().startswith(b'#STORIES GAME VCS'):
            upgrade_foliage(package.resolve(strict=True))
