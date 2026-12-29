"""Check the unskipped vehicle return and final camera pans in a US JER_A03 trace."""
import argparse
import math
import re
from pathlib import Path


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def vector(value):
    xyz = tuple(map(float, value.split(',')))
    require(len(xyz) == 3 and all(map(math.isfinite, xyz)), 'Invalid world coordinates')
    return xyz


def inspect(log):
    # Addresses identify the reference disc's two branches in this offline test only.
    start = log.find('m=45 ip=0xc41a9 op=007b')
    end = log.find('REGISTER JER_A03 host=JER_A03', start)
    require(0 <= start < end, 'Expected the vehicle branch through mission completion')
    scene = log[start:end]
    require(not re.search(r'^(?:SKIP|FAULT|UNBOUND|MISSING|PREVIEW|MESSAGE M_FAIL)\b', scene, re.M),
            'Return sequence was interrupted or skipped')
    rows = [dict(field.split('=', 1) for field in line.split()[2:] if '=' in field)
            for line in scene.splitlines() if line.startswith('TEST shot ms=')]
    require(rows, 'Enable shots on before returning to the base')
    car = re.search(r'ip=0xc443d op=01b6 @\d+=(\d+) ', scene)
    require(car and any(row.get('car') == car[1] for row in rows), 'Missing player vehicle route')
    ride = [vector(row['player']) for row in rows if row.get('car') == car[1]]
    require(math.dist(ride[0], ride[-1]) > 25, 'Vehicle did not reach the dialogue area')
    passenger = re.search(r'op=00e8 \$\d+=(\d+) @\d+=(\d+)', scene)
    require(passenger and passenger[2] == car[1], 'Missing passenger exit command')
    key = 'ped' + passenger[1]
    require(any(key in row and math.dist(vector(row[key]), vector(row['player'])) > 1
                for row in rows if row.get('car') == car[1]), 'Passenger remained in the vehicle')
    actors = re.findall(r'op=00ee @\d+=(\d+) ', scene)
    require(len(set(actors)) == 3, 'Missing infantry walk commands')
    for handle in set(actors):
        key = 'ped' + handle
        points = [vector(row[key]) for row in rows if key in row]
        require(points and min(pt[2] for pt in points) > 0, f'Actor {handle} below base')
        require(math.dist(points[0], points[-1]) > 1, f'Actor {handle} did not move')
    guns = set(re.findall(r'op=00f4 @\d+=(\d+) ', scene))
    require(len(guns) == 2 and guns.issubset(actors), 'Missing soldier aim commands')
    for clip in ('fa_right', 'fiercein', 'fiercemid', 'fierceout'):
        require(re.search(rf'^GESTURE \d+ v\d+ {clip} .*active=1', scene, re.M), f'Missing {clip}')
    require(any(all(float(row[k].split(',')[0]) > .1 for k in ('v538', 'v1'))
                for row in rows if 'v538' in row and 'v1' in row), 'No overlapping speech and gesture')
    # Two consecutive pans last five seconds each. Split by the actual command
    # times so that a hard cut between stationary views cannot pass this check.
    starts = [int(t) for t in re.findall(r'^(\d+) \S+ m=45 ip=\S+ op=00ba [^\n]+ 1$', scene, re.M)]
    durations = (5000, 5000, 50000, 10000, 7000, 6000)
    require(len(starts) == len(durations), 'Expected six scripted pans')
    for i, (start_ms, duration) in enumerate(zip(starts, durations)):
        end_ms = min(start_ms + duration, starts[i+1] if i+1 < len(starts) else math.inf)
        samples = [row for row in rows if start_ms <= int(row['ms']) < end_ms and row.get('pan') == str(duration)]
        require(len(samples) >= 2, f'Missing {duration} ms interpolation')
        positions = [vector(row['camera']) for row in samples]
        require(max(math.dist(a, vector(row['requested'])) for a, row in zip(positions, samples)) < .25,
                f'Camera diverged during {duration} ms pan')
        if i == 0:
            require(math.dist(vector(samples[0]['aim']), vector(samples[-1]['aim'])) > .2,
                    'The overlook camera did not tilt')
        else:
            require(math.dist(positions[0], positions[-1]) > .1, f'Stationary {duration} ms pan')
    walk = [vector(row['player']) for row in rows if row.get('pan') == '10000']
    require(math.dist(walk[0], walk[-1]) > 9, 'Player did not walk away from the base')
    return f'{len(rows)} camera samples, car {car[1]}, passenger exit, three NPCs, gestures and walk verified'


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', nargs='?', type=Path, default=Path('build/runtime.log'))
    print(inspect(parser.parse_args().log.read_text(encoding='utf-8', errors='replace')))
