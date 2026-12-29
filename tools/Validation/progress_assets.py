"""Lightweight sandbox checks. Presence and conversion cannot prove playback."""
from collections import defaultdict
import csv
import struct
import subprocess
from .story import BUILD, PACK, ROOT, inventory


def members(base, external=False):
    image = base.with_suffix('.img')
    size = image.stat().st_size
    if external:
        records = struct.iter_unpack('<II24s', base.with_suffix('.dir').read_bytes())
    else:
        with image.open('rb') as stream:
            magic, count = struct.unpack('<4sI', stream.read(8))
            if magic != b'VER2' or not 0 < count <= size // 32:
                raise ValueError('Invalid IMG header')
            records = struct.iter_unpack('<II24s', stream.read(count * 32))
    names = set()
    for start, length, raw in records:
        name = raw.split(b'\0')[0].decode('ascii').lower()
        if name in names or not length or (start + length) * 2048 > size:
            raise ValueError('Invalid IMG entry ' + name)
        names.add(name)
    return names


def models(kind, filename, roster, files):
    rows = {}
    path = PACK / 'data' / filename
    for line in path.read_text('latin1').splitlines() if path.is_file() else ():
        row = [part.strip().lower() for part in line.split(',')]
        if row[0].isdigit() and len(row) >= 4:
            rows[int(row[0])] = row
    # SA resolves vehicle and weapon models by the original host IDE name.
    # Match that name independently of the DLC row and check the VCS TXD.
    aliases = {}
    host = BUILD / 'sandbox/data' / filename
    if kind in ('vehicle', 'weapon') and host.is_file():
        for line in host.read_text('latin1').splitlines():
            fields = line.replace(',', ' ').split()
            if len(fields) >= 3 and fields[0].isdigit():
                aliases[int(fields[0])] = fields[1].lower()
    result = []
    for model in roster:
        if model['kind'] != kind:
            continue
        slot = model.get('sa')
        row = rows.get(slot, ['', model['name'], f"vcs{model['id']}", ''])
        dff, txd = row[1] + '.dff' in files, row[2] + '.txd' in files
        result.append(dict(id=model['id'], slot=slot, model=row[1], texture=row[2], type=row[3],
                           dff=dff, txd=txd, ready=slot in rows and dff and txd and row[1] == aliases.get(slot, model['name'].lower())
                           and row[2] == f"vcs{model['id']}"))
    return result


def present(name, size=None):
    path = PACK / name
    return path.is_file() and (path.stat().st_size == size if size else path.stat().st_size > 0)


def check(exe, *args):
    proc = subprocess.run([BUILD / exe, *args], cwd=ROOT, capture_output=True, timeout=90)
    return proc.returncode == 0, (proc.stdout + proc.stderr).decode(errors='replace').strip()[-300:]


def measure(current, prior):
    checks, audio, issues = [], [], {}
    groups = defaultdict(list)
    for line in (PACK / '.install/core.sha256').read_text().splitlines()[1:]:
        name, size, _ = line.rsplit(' ', 2)
        if name.startswith('audio/'):
            groups['Radio streams' if name.endswith('.vb') else 'Wave files' if name.endswith('.wav')
                   else 'Radio index'].append((name, int(size)))
        elif name in ('data/timecyc.dat', 'data/weather.dat', '.install/source/timecyc.bin'):
            groups['Weather tables'].append((name, int(size)))
    groups['Frontend SFX'] = [('audio/sfx/' + key + '.wav', None) for key in
                              'armbomb beep gateopen gatestop go highlight pager partmission weapon weaponlow'.split()]
    groups['Mission tune'] = [('audio/MISCOM2.wav', None), ('audio/THEME.wav', None)]
    groups['World files'] = [(name, None) for name in (
        'data/maps/city.ide data/maps/city.ipl data/maps/city1.ipl data/maps/city2.ipl data/maps/city3.ipl '
        'data/maps/buildings.dat data/maps/enex.tsv data/maps/rooms.tsv data/map.zon models/city.img '
        'models/radar.img data/radar.tsv models/vcsicons.txd data/water.dat data/paths/traffic.dat').split()]
    groups['Ped animation'] = [('anim/ped.ifp', None)]
    ratios = {}

    def record(name, passed, total, method, details=''):
        if total <= 0:
            raise ValueError('Empty inventory: ' + name)
        ratios[name] = passed / total
        checks.append(dict(name=name, passed=passed, total=total, method=method, details=details))
        if passed != total:
            issues[name] = f'{passed}/{total} • {details[:160]}'

    for name, items in sorted(groups.items()):
        absent = [f for f, size in items if not present(f, size)]
        record(name, len(items) - len(absent), len(items), 'Receipt size' if items[0][1] else 'Nonempty files',
               ', '.join(absent[:5]))
        if items[0][0].startswith('audio/'):
            audio.append(checks[-1])
    for name, exe, args in (
        ('Core installer', 'check_assets.exe', ['--check-core']),
        ('Runtime package', 'check_assets.exe', ['--check']),
        ('Slot tests', 'save_test.exe', []),
    ):
        ok, detail = check(exe, *args)
        record(name, int(ok), 1, exe, detail.splitlines()[-1] if detail else '')

    # Report the deployed disc inventory. A development cache may belong to an earlier installation.
    slots = {}
    if present('data/models.tsv'):
        for line in (PACK / 'data/models.tsv').read_text('ascii').splitlines():
            src, dest, kind = line.split()
            slots[int(src), kind] = int(dest)
    roster = []
    with (PACK / '.install/roster.tsv').open(encoding='ascii', newline='') as source:
        for row in csv.DictReader(source, delimiter='\t'):
            i = int(row['id'])
            kind = {'4': 'weapon', '6': 'vehicle', '7': 'ped'}[row['type']]
            roster.append(dict(id=i, kind=kind, name=row['model'], sa=slots.get((i, kind))))
    ok, detail = check('check_assets.exe', '--check-core')
    record('Disc conversion', int(ok), 1, 'SHA-256, scripts, scenes and captions', detail)
    files = members(PACK / 'models/gta3') if present('models/gta3.img') else set()
    vehicles = models('vehicle', 'vehicles.ide', roster, files)
    for name, rows in [('Vehicle roster', vehicles), ('Ped roster', models('ped', 'peds.ide', roster, files)),
                       ('Weapon roster', models('weapon', 'default.ide', roster, files))]:
        missing = [str(r['id']) for r in rows if not r['ready']]
        record(name, len(rows) - len(missing), len(rows), 'IDE + IMG pair', 'Missing IDs ' + ', '.join(missing[:15]) if missing else '')
        # Unassigned source entries are coverage gaps, not demonstrated release failures.
        if files and any(r['ready'] for r in rows) and all(r['ready'] or r['slot'] is None for r in rows):
            issues.pop(name, None)

    cuts = members(PACK / 'anim/cuts', external=True)
    scenes = []
    # A disc-only package may have all three scene streams with no retargeted cast yet.
    cast = inventory() if present('data/cutscenes.tsv') else {}
    expected = {name[:-4].upper() for name in cuts if name.endswith('.cut')}
    # InstallerTest checks INTRO's intro_point clip separately. Only the
    # 48 cinematics have an ACT2 bank. Keep INTRO in the archive count.
    cinematic = expected - {'INTRO'}
    bound = {key for key, row in cast.items() if present(
        f'.install/retarget/{key.lower()}/actors.bin', 12 + row['actors'] * (24 + row['frames'] * 24))}
    if len(cinematic) != 48 or 'INTRO' not in expected or cast.keys() - cinematic:
        raise ValueError('Unexpected PS2 scene inventory')
    record('Scene cast index', len(cinematic & bound), len(cinematic), 'Cinematic keys and ACT2 sizes',
           'Missing scene bindings' if cinematic - bound else 'INTRO is checked separately in the archive')
    for key in sorted(expected):
        row = cast.get(key, dict(area=None, frames=None, actors=None))
        valid = all(key.lower() + ext in cuts for ext in ('.cut', '.dat', '.ifp'))
        scenes.append(dict(key=key, **row, converted=valid, natural=key in current['natural'],
                           skipped=key in current['skipped'], ever=key in prior['natural'],
                           everSkipped=key in prior['skipped']))
    record('Scene packages', sum(r['converted'] for r in scenes), len(scenes), 'CUT + DAT + IFP')
    return checks, audio, vehicles, scenes, ratios, issues
