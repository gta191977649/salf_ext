"""Extend an existing generated VCS package without rewriting installation receipts."""
import argparse
from pathlib import Path
from tempfile import TemporaryDirectory

from tools.Assets import script_assets as assets
from tools.Assets.disc import check
from tools.Assets.ide import definitions
from tools.Assets.player_assets import load_disc
from tools.Build.mission_pack import apply_surface_light
from tools.Installer import model_slots
from tools.Installer.models import archive_members


def upgrade(root):
    root = root.resolve(strict=True)
    host = root.parents[1]
    manifest = root / 'data/gta.dat'
    original = manifest.read_bytes()
    lines = original.decode('ascii').splitlines()
    check(lines[0] == '#STORIES GAME VCS', 'Expected a generated VCS package')
    roles = [('#STORIES OBJECTS', 'objects.tsv'), ('IMG', 'baxter.img'), ('IDE', 'baxter.ide')]
    paths = {}
    for role, filename in roles:
        matching = [line for line in lines if line.startswith(role + ' ') and
                    line.upper().endswith('\\' + filename.upper())]
        check(len(matching) == 1, f'Expected a single {filename} reference')
        path = (host / matching[0].split()[-1]).resolve(strict=True)
        check(path.is_relative_to(root), f'Expected package-owned {filename}')
        paths[filename] = path
    rows = [row.split() for row in paths['objects.tsv'].read_text('ascii').splitlines()]
    if assets.SPECIAL_PICKUPS <= {name for name, _, _ in rows}:
        return
    expected = (root / '.install/stock.dat').read_text('ascii').splitlines()
    expected = model_slots.plan(root, 'VCS', expected, root)
    # The foliage upgrade can already have published a generated world IDE.
    world = str((root / 'data/maps/world.ide').relative_to(host)).upper()
    updated_world = str((root / 'data/maps/slots/world.ide').relative_to(host)).upper()
    if 'IDE ' + updated_world in lines and 'IDE ' + world in expected:
        expected[expected.index('IDE ' + world)] = 'IDE ' + updated_world

    def without_weapons(items):
        return [line for line in items if not line.startswith('#STORIES WEAPONS ')]
    check(without_weapons(lines) == without_weapons(expected), 'Custom manifest preserved')
    image, = root.glob('*.iso')
    disc = load_disc(image, False)
    game = assets.GameData(disc)
    metadata = assets.ModelDefinitions(game, assets.cv)
    shared = assets.u32(game.data, assets.u32(game.data, assets.u32(game.data, 96)) + 2 * 28)
    source = {assets.u32(game.data, game.model(i) + 8): i for i in range(game.model_count) if game.model(i)}
    used = model_slots.definitions(host, root).keys() | model_slots.definitions(host, host).keys()
    slots = (i for i in range(model_slots.EXTENDED_START, model_slots.EXTENDED_END) if i not in used)
    existing = {int(row[2]): row for row in rows}
    members = archive_members(paths['baxter.img'])
    added = []
    with TemporaryDirectory(dir=root) as folder, (disc / 'GTA3PS2.IMG').open('rb') as archive:
        work = Path(folder)
        collisions = assets.cv.load_collisions(game, archive)
        for name in sorted(assets.SPECIAL_PICKUPS):
            model = source[assets.model_name_key(name)]
            if model in existing:
                check(f'vco{model}.dff' in members, f'Missing existing atomic {model}')
                existing[model][0] = name
                continue
            row, definition = assets.export_object(game, archive, metadata, collisions, shared,
                                                  name, model, next(slots), work)
            added.append(definition)
            rows.append([name, str(row[2]), str(model)])
            for ext in (['.dff', '.txd'] if row[3] else ['.dff']):
                key = row[1] + ext
                check(key not in members, f'Duplicate Baxter member {key}')
                members[key] = (work / key).read_bytes()
        check('vcpicks.col' not in members, 'Existing pickup collision archive')
        members['vcpicks.col'] = b''.join(p.read_bytes() for p in sorted(work.glob('*.col')))
        assets.renderware.img(work / 'baxter.img', sorted(members.items()))
        apply_surface_light(work / 'baxter.img')
        ide = paths['baxter.ide'].read_text('ascii')
        (work / 'baxter.ide').write_text(ide.rstrip() + '\n' + definitions(added), 'ascii')
        (work / 'objects.tsv').write_text(''.join(' '.join(row) + '\n' for row in rows), 'ascii')
        outputs = []
        for role, filename in roles:
            directory = 'models/pick' if role == 'IMG' else 'data/maps/pick'
            target = root / directory / filename
            start = role + ' ' + str(paths[filename].relative_to(host)).upper()
            replacement = str(target.relative_to(host)).upper()
            check(role != 'IMG' or len(replacement) <= 38, 'Archive path too long')
            lines[lines.index(start)] = role + ' ' + replacement
            check(not target.exists() or target.read_bytes() == (work / filename).read_bytes(),
                  f'Custom generated file preserved in {target}')
            outputs.append((work / filename, target))
        for path, target in outputs:
            target.parent.mkdir(exist_ok=True, parents=True)
            if not target.exists():
                path.replace(target)
        (work / 'gta.dat').write_text('\n'.join(lines) + '\n', 'ascii')
        check(original == manifest.read_bytes(), 'Manifest changed during conversion')
        (work / 'gta.dat').replace(manifest)
        print(f'VCS pickups added={len(added)} reused={len(assets.SPECIAL_PICKUPS) - len(added)}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('package', type=Path)
    upgrade(parser.parse_args().package)
