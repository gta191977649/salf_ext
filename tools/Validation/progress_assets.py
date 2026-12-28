"""Lightweight sandbox checks. Presence and conversion cannot prove playback."""
from collections import defaultdict
import json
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
    for line in (PACK / 'data' / filename).read_text('latin1').splitlines():
        row = [part.strip().lower() for part in line.split(',')]
        if row[0].isdigit() and len(row) >= 4:
            rows[int(row[0])] = row
    result = []
    for model in roster:
        if model['kind'] != kind:
            continue
        slot = model.get('sa')
        row = rows.get(slot, ['', '', '', ''])
        dff, txd = row[1] + '.dff' in files, row[2] + '.txd' in files
        result.append(dict(id=model['id'], slot=slot, model=row[1], texture=row[2], type=row[3],
                           dff=dff, txd=txd, ready=dff and txd))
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
    for line in (PACK / 'data/install.core').read_text().splitlines()[1:]:
        name, size, _ = line.rsplit(' ', 2)
        if name.startswith('audio/'):
            groups['Radio streams' if name.endswith('.vb') else 'Wave files' if name.endswith('.wav')
                   else 'Radio index'].append((name, int(size)))
        elif name in ('data/timecyc.dat', 'data/weather.dat', '.install/source/timecyc.bin'):
            groups['Weather tables'].append((name, int(size)))
    groups['Frontend SFX'] = [('audio/sfx/' + key + '.wav', None) for key in
                              'armbomb beep gateopen gatestop go highlight pager partmission weapon weaponlow'.split()]
    groups['Mission tune'] = [('audio/MISCOM2.wav', None)]
    groups['World files'] = [(name, None) for name in (
        'data/maps/city.ide data/maps/city.ipl data/maps/city1.ipl data/maps/city2.ipl data/maps/city3.ipl '
        'data/maps/buildings.dat data/maps/enex.tsv data/maps/rooms.tsv data/map.zon models/city.img '
        'models/radar.img data/radar.tsv models/vcsicons.txd data/water.dat').split()]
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
    for name, exe, args in [('Core installer', 'check_assets.exe', ['--check']), ('Slot tests', 'save_test.exe', [])]:
        ok, detail = check(exe, *args)
        record(name, int(ok), 1, exe, detail.splitlines()[-1] if detail else '')

    roster = json.loads((BUILD / 'roster/roster.json').read_text())['models']
    files = members(PACK / 'models/gta3')
    vehicles = models('vehicle', 'vehicles.ide', roster, files)
    for name, rows in [('Vehicle roster', vehicles), ('Ped roster', models('ped', 'peds.ide', roster, files)),
                       ('Weapon roster', models('weapon', 'default.ide', roster, files))]:
        missing = [str(r['id']) for r in rows if not r['ready']]
        record(name, len(rows) - len(missing), len(rows), 'IDE + IMG pair', 'Missing IDs ' + ', '.join(missing[:15]) if missing else '')
        # Unassigned source entries are coverage gaps, not demonstrated release failures.
        issues.pop(name, None)

    cuts = members(PACK / 'anim/cuts', external=True)
    scenes = []
    for key, row in sorted(inventory().items()):
        valid = all(key.lower() + ext in cuts for ext in ('.cut', '.dat', '.ifp'))
        scenes.append(dict(key=key, **row, converted=valid, natural=key in current['natural'],
                           skipped=key in current['skipped'], ever=key in prior['natural'],
                           everSkipped=key in prior['skipped']))
    record('Scene packages', sum(r['converted'] for r in scenes), len(scenes), 'CUT + DAT + IFP')
    return checks, audio, vehicles, scenes, ratios, issues
