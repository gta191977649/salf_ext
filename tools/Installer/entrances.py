"""Resolve the US store registration tables against PS2 sector swaps and model markers."""
import re
import struct

from portals import model_markers, world_marker
from ps2 import Level, interior_dimension
from tools.Assets.disc import check


def store_tables(scan, script):
    # Use the VM scanner for operand boundaries. Read full-precision float literals
    # from MAIN.SCM instead of the rounded decimal diagnostics.
    sequence = []
    entries = []
    for line in scan.splitlines():
        words = line.split()
        if len(words) < 4 or words[1] != b'm=-1':
            continue
        ip = int(words[2].split(b'=')[1], 16) + 8
        args = [words[3][3:].decode('ascii'), *[w.decode('latin1') for w in words[4:]]]
        if args[0] == '0005' and len(args) == 3 and args[1].startswith('$') and script[ip + 4] == 9:
            args[2] = str(struct.unpack_from('<f', script, ip + 5)[0])
        if (args[0] == '0006' and len(args) == 3 and args[2].startswith('"SH_') and
                [r[0] for r in sequence[-6:]] == ['0005'] * 4 + ['0004'] * 2):
            record = sequence[-6:]
            if all(r[1].startswith('$') for r in record):
                entries.append((tuple(float(r[2]) for r in record[:4]), int(record[4][2]), int(record[5][2])))
        sequence.append(args)
    check(len(entries) == 30, 'Incomplete shop registrations')
    states, hashes, types, props = {}, [], {}, {}
    default = None
    for i, cmd in enumerate(sequence):
        if cmd[:2] == ['001b', '@0=0'] and cmd[2:] == ['0']:
            block = sequence[i:i + 40]
            if len(block) == 40 and all(block[j*4] == ['001b', '@0=0', str(j)] and
                    block[j*4+1][0] == '0022' and block[j*4+2][:2] == ['0004', '@0=0'] for j in range(10)):
                states = {j: int(block[j*4+2][2]) for j in range(10)}
                hashes = [int(r[2]) & 0xffffffff for r in sequence[i+39:i+61] if r[:2] == ['0004', '@4=0']]
        if cmd[0] != '037b':
            continue
        if len(cmd) == 5 and cmd[2:4] == ['-1', '@3=0'] and re.fullmatch('"[A-Z]"', cmd[4]):
            if sequence[i-2][:2] == ['001b', '@1=0']:
                types[int(sequence[i-2][2])] = cmd[4][1]
            else:
                default = cmd[4][1]
        if len(cmd) == 7 and cmd[3] == '@0=0' and sequence[i-1][:2] == ['02e2', '@0=0']:
            props[int(cmd[4])] = (int(sequence[i-1][2]), int(cmd[5]), int(cmd[6]))
    check(len(states) == 10 and len(hashes) == 6 and len(types) == 8 and default and len(props) == 26,
          f'Unexpected shop tables {len(states)} {len(hashes)} {len(types)} {default} {len(props)}')
    return entries, states, hashes, types, default, props


def shops(scan, disc, game):
    entries, states, hashes, types, default, props = store_tables(scan, disc.files['MAIN.SCM'])
    matrices = {index: matrix for index, _, matrix, _ in game.entities()}
    levels = {key: Level(disc, key) for key in ('MAINLA', 'BEACH')}
    records = []
    for i, (entry, kind, building) in enumerate(entries):
        land = 'MAINLA' if entry[0] < 0 else 'BEACH'
        level = levels[land]
        key = hashes[building - 1 + (0 if land == 'MAINLA' else 3)]
        state = states[kind]
        sectors = {(s[2], s[3]) for s in level.interior_sectors().values()}
        candidates = []
        for entity, ident, status, _, model, slot, _ in level.swaps:
            if ident == key and state == status and (slot, state) in sectors:
                for category, subtype, _, marker in model_markers(game, model):
                    if category == 2 and subtype == 0:
                        candidates.append((model, slot, matrices[entity], marker))
        check(len(candidates) == 1, f'No unique door for shop {i}')
        model, slot, matrix, marker = candidates[0]
        tag = types.get(state, default)
        furniture = []
        for category, subtype, flag, point in model_markers(game, model):
            if category not in props or not subtype or chr(flag & 255).upper() != tag:
                continue
            prop, health, mode = props[category]
            furniture.append(dict(model=prop, transform=world_marker(matrix, point),
                                  health=health if mode in (2, 3) else None))
        records.append(dict(id=f'SHOPMON_{i:02d}', entry=entry, exit=world_marker(matrix, marker),
                            hash=key, state=state, model=model, sourceDimension=interior_dimension(land, slot, state),
                            furniture=furniture))
    return records
