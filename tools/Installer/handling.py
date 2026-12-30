"""Build a complete SA handling.cfg from either Stories vehicle inventory."""
from pathlib import Path
import re
import struct

from tools.Assets.disc import u32
from tools.Installer.model_names import game_data


def water_profiles(root):
    """SLUS-21590 stores boat resistance as two 16-byte aligned vectors."""
    data = game_data(root, 'VCS')
    if data is None:
        raise ValueError('Expected the VCS US ISO for boat profiles')
    count, table = struct.unpack_from('<II', data, 56)
    for line in (root / 'data/vehicles.tsv').read_text('ascii').splitlines():
        source, _, kind, *_ = line.split()
        if kind not in ('1', '2'):
            continue
        model = int(source)
        if not 0 <= model < count:
            raise ValueError('Invalid boat source ID')
        info = u32(data, table + model * 4)
        general = u32(data, info + 0x38)
        water = u32(data, info + 0x44)
        if not info or not water or not general or not u32(data, general + 0xd0) & 0x08000000:
            raise ValueError(f'Missing boat handling for {model}')
        centre = struct.unpack_from('<3f4xI', data, general + 0xa0)
        dynamics = struct.unpack_from('<8f3f4x3f', data, water)
        lean = None
        if kind == '2':
            profile = u32(data, info + 0x48)
            if not profile:
                raise ValueError(f'Missing JetSki profile for {model}')
            lean = struct.unpack_from('<3f', data, profile)
        # VCS omits the SA high-speed compression field. Boats use
        # these values for water drag, wave damping, braking and lateral grip.
        suspension = struct.unpack_from('<6f', data, general + 0x74)
        yield model, (centre, dynamics, lean, suspension)



def compiled_rows(root, vcs):
    """Normalize both decoded PS2 layouts before converting units."""
    source = root / '.install/source/handling.ps2'
    for line in source.read_text('ascii').splitlines():
        f = line.split()
        if not f or f[0] == 'id':
            continue
        if vcs:
            if len(f) != 36:
                raise ValueError('Invalid VCS handling record')
            yield (int(f[0]), *map(float, f[1:15]), chr(int(f[15])), chr(int(f[16])), int(f[17]), f[18:])
        else:
            if len(f) != 19:
                raise ValueError('Invalid LCS handling record')
            yield (int(f[0]), *map(float, f[1:3] + f[8:18] + f[3:5]), f[5], f[6], int(f[7]), [])


def donors(root, vcs):
    data = root / 'data' if vcs else root.parents[1] / 'data'
    by_slot, by_key = {}, {}
    for line in (data / 'vehicles.ide').read_text('latin1').splitlines():
        fields = re.split(r'[\s,]+', line.strip())
        if len(fields) >= 6 and fields[0].isdigit():
            by_slot[int(fields[0])] = fields[4]
            by_key.setdefault(fields[5], fields[4])
    if vcs:
        return {int(i): by_slot[int(model)] for i, model, kind in
                map(str.split, (data / 'models.tsv').read_text().splitlines()) if kind == 'vehicle'}
    result = {}
    for row in (root / 'data/vehicles.tsv').read_text().splitlines()[1:]:
        fields = row.split()
        if fields[1] in by_key:
            result.setdefault(int(fields[5]), by_key[fields[1]])
    return result


def convert(root: Path, title: str, dest: Path, *, legacy_boats=False):
    vcs = title == 'VCS'
    original = (root.parents[1] / 'data/handling.cfg').read_text('latin1').splitlines()
    templates = {line.split()[0]: line.split() for line in original if line and line[0].isalnum()}
    if len(templates) != 210 or any(len(row) != 36 for row in templates.values()):
        raise ValueError('Expected SA US handling.cfg with 210 vehicle records')
    boats = dict(water_profiles(root)) if vcs else {}
    bindings = donors(root, vcs)
    spare = iter(sorted(set(templates) - set(bindings.values())))
    mapped = {}
    for record in compiled_rows(root, vcs):
        (source, mass, turn, accel, inertia, speed, flat, reverse, brake, brake_bias, steer,
         loss, bias, traction, collision, drive, engine, gears, ratios) = record
        donor = bindings.get(source)
        # SA accepts only 210 predefined names. Distinct Stories profiles can share
        # a chassis. Allocate unique keys locally without touching the host table.
        key = donor if donor in templates and donor not in mapped else next(spare)
        row = templates.get(donor, templates[key]).copy()
        row[0] = key
        row[1:3] = mass, turn
        row[8:11] = traction, loss, bias
        row[11:17] = gears, speed * 180, accel * 2500 * (4 if drive == '4' else 2) / .4, inertia, drive, engine
        row[17:19] = brake * 2500, brake_bias
        row[20] = steer
        row[29] = collision * mass / 2000
        # The retail parser skips semicolon comments. Preserve source IDs, the
        # PS2 reverse/flat limits and the VCS gear table without extra columns.
        lines = [f';STORIES {source} {key} {speed:.9g} {flat:.9g} {reverse:.9g} {gears}']
        if source in boats:
            centre, dynamics, lean, suspension = boats.pop(source)
            if not legacy_boats:
                row[21:28] = *suspension[:2], 0, *suspension[2:]
            row[4:8] = centre
            lines.append(';BOAT ' + ' '.join(f'{value:.9g}' for value in dynamics))
            if lean is not None:
                lines.append(';JETSKI ' + ' '.join(f'{value:.9g}' for value in lean))
        for start in range(0, len(ratios), 9):
            lines.append(';GEARS ' + ' '.join(ratios[start:start+9]))
        lines.append('\t'.join(f'{v:.9g}' if isinstance(v, float) else str(v) for v in row))
        if any(len(line) > 250 for line in lines):
            raise ValueError('Oversized handling line')
        mapped[key] = lines
    if boats or len(mapped) != (111 if vcs else 81):
        raise ValueError('Incomplete handling table')
    result = []
    for line in original:
        key = line.split()[0] if line and line[0].isalnum() else None
        result.extend(mapped.get(key, [line]))
    dest.write_text('\n'.join(result) + '\n', 'latin1')
