"""Check the current foreground sandbox ride. This is an assisted vehicle probe."""
import argparse
from pathlib import Path
import re

from tools.Assets.disc import ROOT, check, sha


def inspect(build: Path, modded=False):
    log = (build / 'runtime.log').read_text('utf8', errors='replace')
    asi = sha((build / 'sandbox/scripts/SALF.STORIES.asi').read_bytes())
    check(f'BUILD asi={asi}' in log, 'Wrong deployed ASI')
    check(not re.search(r'^(HALT|BLOCKED|FAILED|FAULT|FROZEN)\b', log, re.M), 'Runtime failed')
    check('RIDE end' in log, 'Incomplete scripted ride')
    fleet = re.findall(r'^FLEET model=(\d+) car=(\d+) type=(\d+) mass=([\d.]+)', log, re.M)
    check(len(set(handle for _, handle, _, _ in fleet)) == 4, 'Vehicle handle collision')
    check([(int(slot), int(kind), round(float(mass))) for slot, _, kind, mass in fleet] ==
          [(22233, 5, 979), (22247, 5, 5000), (473, 5, 800), (606, 0, 1000)], 'Wrong fleet')
    thrust = '1.0625' if modded else '1'
    check(f'RIDE cfg=1 paint=1 slots=76,52 thrust={thrust} ' in log, 'Wrong handling or paint')
    check('swimming=1 wet=1' in log, 'Missing swim approach')
    mounts = re.findall(r'^BOAT board swimmer=1 handle=(\d+) range=[\d.]+ seated=1', log, re.M)
    check(mounts == [fleet[0][1]] * 2, 'Boarding or reboarding failed')
    clips = re.findall(r'^BOAT rider=\S+ clip=(\S+)', log, re.M)
    for name in ['js_on_r', 'v187', 'v190', 'js_off_r', 'js_on_l', 'v187']:
        check(name in clips, 'Missing rider animation ' + name)
        clips = clips[clips.index(name) + 1:]
    times = {int(t): (name, float(elapsed), float(weight))
             for name, t, elapsed, weight in re.findall(
                 r'^RIDE motion=(\w+) t=(\d+) elapsed=([\d.]+) weight=([\d.]+)', log, re.M)}
    for t, (name, low, high) in {
            5800: ('js_on_r', .8, 1.8), 7500: ('v187', .02, .04), 8500: ('v190', .08, .11),
            26100: ('js_off_r', .3, 1.2), 30100: ('js_on_l', .6, 1.8), 31200: ('v187', .02, .04)
    }.items():
        actual, elapsed, weight = times.get(t, ('', 0, 0))
        check(actual == name and low < elapsed < high and weight >= .95, f'Invalid rider playback at {t}')
    run = re.search(r'RIDE fleet=1 driver=1 distance=([\d.]+) pass=1', log)
    check(run and float(run[1]) > 100, 'Failed sustained drive')
    samples = {}
    for line in log.splitlines():
        if line.startswith('RIDE t='):
            row = {key: float(value) for key, value in (item.split('=') for item in line.split()[1:])}
            samples[int(row['t'])] = row
    check(samples[8500]['lean'] > .2 and abs(samples[11000]['lean']) < .01, 'Steering response')
    check(abs((samples[9200]['heading'] - samples[7500]['heading'] + 180) % 360 - 180) > 10, 'No turn')
    cruise = [row for t, row in samples.items() if 7500 <= t <= 18500]
    check(len(cruise) >= 10 and all(row['driver'] and row['up'] > .75 and row['water'] > -999
                                   for row in cruise), 'Lost driver, surface or upright attitude')
    check(min(row['pitch'] for row in cruise) > -.2 and
          min(row['freeboard'] for row in cruise) > -.55, 'Excessive bow dive or submergence')
    check(samples[28300]['swimming'] and not samples[28300]['driver'] and samples[31200]['driver'],
          'Dismount or re-entry failed')
    print(f'Assisted ride passed on {asi[:12]}, thrust {thrust}, distance {run[1]}')
    print('Sampled hull origin relative to waves, forward-axis Z and speed')
    for key in ['freeboard', 'pitch', 'speed']:
        values = [row[key] for row in cruise]
        print(f'{key} {min(values):.3f} to {max(values):.3f}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--modded', action='store_true')
    inspect(ROOT / 'build', parser.parse_args().modded)
