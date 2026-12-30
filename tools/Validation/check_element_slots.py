"""Audit active IDE registrations against SA without modifying either package."""
from argparse import ArgumentParser
from collections import Counter
import json
from pathlib import Path

from tools.Installer.model_names import directory
from tools.Installer.model_slots import EXTENDED_START, EXTENDED_END, definitions


def stream_audit(root, package):
    lines = (package/'data/gta.dat').read_text('ascii').splitlines()
    def entries(path):
        with path.open('rb') as stream:
            return directory(stream)
    indices = {parts[1]: root / parts[2] for line in lines
               if len(parts := line.split()) == 3 and parts[0] == '#STORIES'}
    stock, mounted = set(), []
    for role, name in [('HOST_GTA3_INDEX', 'gta3'), ('HOST_INTERIOR_INDEX', 'gta_int')]:
        original = entries(root/'models'/f'{name}.img')
        stock.update(r for r in original if r[-1].endswith(('.dff', '.col')))
        index = entries(indices[role])
        mounted.extend(index)
    missing = sorted(r[-1] for r in stock - set(mounted))
    names = {r[-1] for r in stock}
    shadowed = []
    for line in lines:
        parts = line.split()
        if len(parts) == 2 and parts[0].upper() == 'IMG':
            items = entries(root/parts[1])
            shadowed.extend(r[-1] for r in items if r[-1] in names)
            mounted.extend(items)
    return {'missing_members': missing, 'shadowed_members': sorted(shadowed),
            'collision_slots': 1 + sum(r[-1].endswith('.col') for r in mounted)}


def audit(root, packages):
    stock = definitions(root, root)
    result = {'stock': len(stock), 'titles': {}}
    for package in packages:
        active = definitions(root, package)
        collisions = sorted(i for i in active.keys() & stock.keys() if active[i] != stock[i])
        free = sorted(set(range(1, EXTENDED_START)) - active.keys() - stock.keys())
        names = {row[1] for group in stock.values() for row in group}
        duplicates = sorted({row[1] for i in active.keys() - stock.keys() for row in active[i] if row[1] in names})
        by_type = Counter(next(iter(sorted(active[i])))[0] for i in collisions)
        result['titles'][package.name] = {
            'shared_names': duplicates,
            'active': len(active), 'different_definitions': len(collisions),
            'conflicts_by_section': dict(sorted(by_type.items())),
            'missing_stock': len(stock.keys() - active.keys()),
            'conflicts': collisions, 'unused_in_ide': free,
            'extended_active': sum(EXTENDED_START <= slot < EXTENDED_END for slot in active),
            'minimum_extra_ids': max(0, len(collisions) - len(free)),
        }
    return result


if __name__ == '__main__':
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--root', type=Path, default=Path('build/sandbox'))
    parser.add_argument('--output', type=Path, default=Path('build/element-slots.json'))
    parser.add_argument('--require-coexistence', action='store_true')
    args = parser.parse_args()
    packages = [p for p in sorted((args.root / 'update').iterdir())
                if (p / 'data/gta.dat').is_file() and
                (p / 'data/gta.dat').read_bytes().startswith(b'#STORIES GAME ')]
    if not packages:
        parser.error('No installed Stories manifests')
    report = audit(args.root, packages)
    for package in packages:
        report['titles'][package.name].update(stream_audit(args.root, package))
    args.output.write_text(json.dumps(report, indent=2) + '\n', 'ascii')
    print('Stock SA model IDs:', report['stock'])
    failures = 0
    for title, entry in report['titles'].items():
        print(title, entry['conflicts_by_section'], 'missing stock', entry['missing_stock'],
              'unused IDE IDs', len(entry['unused_in_ide']), 'extended', entry['extended_active'], 'legacy shortfall', entry['minimum_extra_ids'])
        streams = sum(len(entry[key]) for key in ('missing_members', 'shadowed_members', 'shared_names'))
        print('  name or archive conflicts', streams, 'collision slots', entry['collision_slots'], '/ 255')
        failures += (entry['different_definitions'] + entry['missing_stock'] + streams +
                     max(0, entry['collision_slots'] - 255))
    if args.require_coexistence and failures:
        raise SystemExit('SA IDE coexistence check failed')
