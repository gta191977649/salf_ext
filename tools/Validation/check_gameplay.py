"""Check live weapon, vehicle and audio bindings from an assisted sandbox smoke run."""
from pathlib import Path
import re

from tools.Assets.disc import ROOT, check, sha


def inspect(build: Path):
    game = build / 'sandbox'
    base = game / 'update/gtavcs/data'
    log = (build / 'runtime.log').read_text('utf8', errors='replace')
    session = (game / 'host.log').read_text('utf8', errors='replace').rsplit('HOST installed profile=', 1)[-1]
    check('BUILD asi=' + sha((game / 'scripts/SALF.STORIES.asi').read_bytes()) in log, 'Wrong deployed ASI')
    check('SMOKE end' in log and not re.search(r'^(HALT|BLOCKED|FAILED|FAULT|FROZEN) ', log, re.M),
          'No complete smoke sequence')
    check('CONFIG PS2 vehicles=111 weaponTypes=11 sourceWeapons=40' in log, 'Unexpected profile count')
    check('SFX PS2 samples=369 vehicles=111' in log, 'Missing effect tables')
    profile = re.search(r'^SMOKE profiles=11 handling=(\d+) gears=(\d+) mass=([\d.]+)', log, re.M)
    check(profile, 'Live profile check failed')
    slot, gears, mass = profile.groups()
    table, = (game / line.split(None, 2)[2] for line in (base / 'gta.dat').read_text().splitlines()
              if line.startswith('#STORIES MODEL_TABLE '))
    models = {i: j for i, j, kind in map(str.split, table.read_text().splitlines())
              if kind in ('weapon', 'vehicle', 'ped')}
    source = next(i for i, j in models.items() if j == slot)
    handling = next(line.split() for line in (base.parent / '.install/source/handling.ps2').read_text().splitlines()
                    if line.split()[0] == source)
    check(float(handling[1]) == float(mass) and handling[17] == gears, 'Active vehicle mismatch')
    audio = next(line.split() for line in (base / 'vehaudio.dat').read_text().splitlines()
                 if line.split()[0] == source)
    check('SMOKE active weapon=22' in log and 'SMOKE weapon audio event' in log, 'Missing pistol probe')
    voices = {int(sample): (int(bank), int(sound), int(rate)) for bank, sound, sample, rate in re.findall(
        r'^SFX PS2 slot=(\d+) sound=(\d+) sample=(\d+) rate=(\d+) bytes=\d+ loop=-?\d+ ok=1', session, re.M)}
    check(not re.search(r'^SFX PS2 .*ok=0', session, re.M), 'Audio channel rejected a PS2 sample')
    check(voices.get(91) == (5, 6, 22050) and voices.get(92) == (5, 7, 22050), 'Missing pistol stereo samples')
    check('SMOKE active weapon=31' in log and voices.get(196) == (5, 3, 32000)
          and voices.get(197) == (5, 4, 32000), 'Missing shared-action M249 stereo samples')
    check(int(audio[2]) in voices, 'Missing idle sample for the tested vehicle')
    stream = {i: (j, int(bank)) for i, j, bank in re.findall(r'^STREAM (\d+) => (\d+) ok img=(\d+)', log, re.M)}
    for i, j in models.items():
        check(stream.get(i) == (j, 2), 'Wrong VCS archive or SA slot for roster model ' + i)
    check(len(models) == 310, 'Incomplete model inventory')
    print(f'PASS {len(models)} roster models, 11 isolated hitscan definitions, vehicle {source} slot {slot}, '
          f'idle {audio[2]}, pistol 91/92 at 22050 Hz, M249 196/197 at 32000 Hz')


if __name__ == '__main__':
    inspect(ROOT / 'build')
