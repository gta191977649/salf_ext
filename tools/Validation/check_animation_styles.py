"""Audit the disc association table, converted IFP and the active SALF descriptor dump."""
from collections import Counter, defaultdict
import csv
import json
import subprocess

from tools.Assets import roster
from tools.Assets.animation_styles import associations
from tools.Assets.disc import check, Disc, ISO
from tools.Build.sandbox import BUILD
from tools.Validation.check_ifp import DLC, stream_ifp

OUTPUT = BUILD / 'progress'


def read_host():
    styles = defaultdict(list)
    with (BUILD / 'animstyles.tsv').open(encoding='ascii', newline='') as source:
        for slot, name, block, ordinal, action, clip, script, ready in csv.reader(source, delimiter='\t'):
            index = int(slot)
            check(int(ordinal) == len(styles[index]), f'Incomplete SA group {index}')
            styles[index].append((name.lower(), block.lower(), int(action), clip.lower(), int(script), int(ready)))
    check(styles and sorted(styles) == list(range(len(styles))), 'Run animstyles in the campaign lab first')
    return styles


def call_sites(pairs):
    counts = Counter()
    variable = []
    missing = []
    scan = subprocess.check_output([BUILD / 'scm.exe', 'scan', BUILD / 'disc', 'all'])
    for line in scan.decode('ascii', 'replace').splitlines():
        where, _, command = line.partition(' op=')
        args = command.split()
        if not args or args[0] not in ('0414', '04b4', '0523', '015f'):
            continue
        if args[0] == '015f':
            variable.append((where, args[0], args[2], '', 'Move style'))
        elif args[2].isdigit() and args[3].isdigit():
            key = int(args[2]), int(args[3])
            counts[key] += 1
            if key not in pairs:
                missing.append((where, key))
        else:
            variable.append((where, args[0], args[2], args[3], 'Dynamic clip'))
    check(not missing, f'Unknown literal animation pairs {missing[:5]}')
    return counts, variable


def write(name, headers, rows):
    OUTPUT.mkdir(parents=True, exist_ok=True)
    with (OUTPUT / f'Animation{name}.csv').open('w', encoding='utf-8-sig', newline='') as out:
        writer = csv.writer(out)
        writer.writerow(headers)
        writer.writerows(rows)


def run():
    import zlib
    raw = zlib.decompress(Disc(ISO).file('PS2/GAME.DTZ'))
    rows = associations(raw)
    installed = (DLC / 'data/vcposes.tsv').read_text(encoding='ascii')
    check(installed == ''.join(row.row() for row in rows), 'Installed animation catalog differs from GAME.DTZ')
    clips = [name for name, _ in roster.anim_records(stream_ifp(b'vcposes.ifp'))]
    check(len(clips) == len(rows) and set(clips) == {row.clip for row in rows}, 'IFP name or count mismatch')
    actions = Counter(row.action for row in rows)
    by_group = defaultdict(list)
    for row in rows:
        by_group[row.group].append(row)
    uses, dynamic = call_sites({(row.group, row.action) for row in rows})
    host = read_host()
    moves = roster.movement_names(raw)
    native = {}
    for slot, entries in host.items():
        name, block, _, _, script, ready = entries[0]
        if script < 0 or slot == 0:
            continue
        first = by_group[script][0]
        check((name, block) == (first.style.lower(), first.block.lower()), f'Host name mismatch {slot}')
        check(script in moves and script not in native and len(entries) >= 6, f'Invalid move style {slot}')
        native[script] = slot
    groups = []
    for group, entries in by_group.items():
        first = entries[0]
        state = 'Script clips'
        if group in native:
            state = 'Move group ready' if host[native[group]][0][5] else 'Move group unloaded'
        elif group in moves:
            state = 'No host move group'
        groups.append((group, state, first.style, first.block, len(entries), native.get(group, ''),
                       sum(uses[group, row.action] for row in entries)))
    # Check the generated PEDS.IDE rather than the model table alone.
    lines = [line.split(',') for line in (DLC / 'data/peds.ide').read_text(encoding='latin1').splitlines()]
    peds = {int(row[0]): (row[5].strip().lower(), row[8].strip().lower())
            for row in lines if len(row) > 8 and row[0].strip().isdigit()}
    models = json.loads((roster.OUT / 'roster.json').read_text())['models']
    bound = [m for m in models if m['kind'] == 'ped' and 'stream' in m]
    files = roster.movement_files(raw)
    for model in bound:
        expected = roster.movement_name(model, moves), files[model['group']]
        check(peds[model['sa']] == expected, f"Bad style or IFP dependency {model['stream']}")
    write('Groups', ('VCS group', 'Status', 'Style', 'IFP', 'Bindings', 'SA move group', 'Literal uses'), groups)
    write('Bindings', ('Index', 'Status', 'Group', 'Action', 'Style', 'IFP', 'Source clip', 'Converted clip',
                       'Flags', 'Groups using ID', 'Literal uses'),
          ((r.ordinal, 'Converted', r.group, r.action, r.style, r.block, r.name, r.clip, hex(r.flags),
            actions[r.action], uses[r.group, r.action]) for r in rows))
    write('Host', ('SA group', 'Style', 'IFP', 'Slot', 'Action', 'Clip', 'VCS move group', 'Move group ready'),
          ((slot, name, block, n, action, clip, script if script >= 0 else '', ready)
           for slot, entries in host.items()
           for n, (name, block, action, clip, script, ready) in enumerate(entries)))
    write('Calls', ('Script', 'Opcode', 'Group operand', 'Action operand', 'Status'),
          ((location, op, group, action,
            ('Mapped' if int(group) in native else 'No host move group') if op == '015f' and group.isdigit()
            else kind) for location, op, group, action, kind in dynamic))
    print(f'{len(groups)} groups, {len(rows)} bindings, {len(actions)} actions, {len(bound)} peds')
    print(f'{len(host)} SA groups, {sum(map(len, host.values()))} SA slots, {len(native)}/{len(moves)} move groups')
    print(f'{sum(uses.values())} literal plays, {sum(r[-1] == "Dynamic clip" for r in dynamic)} dynamic plays')
    print('Unmapped movement styles:', ', '.join(str(g) + ' ' + name for g, name in moves.items() if g not in native))


if __name__ == '__main__':
    run()
