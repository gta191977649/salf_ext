"""Compare sampled SA cameras with SCM requests outside motion-captured scenes."""
import argparse
import math
from pathlib import Path
import re

from .check_base_return import require, vector


def inspect(text):
    start = text.find('TEST observe shots=1')
    require(start >= 0, 'Enable shots script before entering the contact')
    trace = text[start:]
    require(not re.search(r'^(?:SKIP pad|ASSERT |FAULT |BLOCKED |MISSING |UNBOUND |TEST observe shots=0)', trace, re.M),
            'Scripted playback was skipped, disabled or interrupted')
    shots = []
    current = None
    actors = set()
    gestures = 0
    follow = 0
    entity_eye = None
    entity_samples = 0
    pose_samples = 0
    moving_clips = set()
    previous = {}
    samples = 0
    max_error = 0.
    for line in trace.splitlines():
        if line.startswith('TEST fixed entity '):
            event = dict(p.split('=', 1) for p in line.split()[3:])
            require(int(event['target']) > 0, 'Invalid fixed camera target')
            current = int(event['ms'])
            entity_eye = vector(event['eye'])
            shots.append(0)
        elif line.startswith('SHOT at '):
            entity_eye = None
            current = int(line.split()[2])
            shots.append(0)
        elif line.startswith(('SKIP ', 'TEST shot end ', 'CONTROL 1 ')) or re.match(
                r'^\d+ .* op=(?:01cf|00b[3456])\b', line):
            current = None
            entity_eye = None
        elif line.startswith('GESTURE '):
            require(line.endswith('active=1'), 'Inactive animation association ' + line)
            gestures += 1
        elif line.startswith('TEST shot ms='):
            fields = [field.split('=', 1) for field in line.split()[2:] if '=' in field]
            row = dict(fields)
            actor = None
            for key, value in fields:
                if re.fullmatch('ped[0-9]+', key):
                    vector(value)
                    actor = key
                    actors.add(key)
                elif actor and re.fullmatch('v[0-9]+', key):
                    blend, time = map(float, value.split(','))
                    require(0 <= blend <= 1.001 and math.isfinite(time) and time >= 0,
                            f'Invalid animation state {actor} {key} at {row["ms"]}')
                    clip = (actor, key)
                    if clip in previous and previous[clip] < time and blend > 0:
                        moving_clips.add(clip)
                    previous[clip] = time
                    pose_samples += 1
            if current is None:
                if row.get('mode') == '18' and 'car' in row:
                    eye, player = vector(row['camera']), vector(row['player'])
                    require(int(row['car']) > 0 and math.dist(eye, player) > .01,
                            'Invalid vehicle camera or vehicle handle')
                    follow += 1
                continue
            require(int(row['ms']) >= current, 'Camera clock moved backwards')
            observed = vector(row['camera'])
            if entity_eye is not None:
                require(row['mode'] == '15', 'Entity target lost its fixed camera')
                requested = entity_eye
                entity_samples += 1
            else:
                requested, aim = vector(row['requested']), vector(row['aim'])
                require(math.dist(requested, aim) > .001, 'Degenerate camera direction')
            error = math.dist(observed, requested)
            require(error <= .1, f"Camera diverged by {error:.3f} at {row['ms']} ms")
            max_error = max(max_error, error)
            vector(row['player'])
            samples += 1
            shots[-1] += 1
    require(samples, 'No samples during active SCM shots')
    return dict(commands=len(shots), sampled=sum(bool(n) for n in shots), samples=samples,
                max_camera_error=round(max_error, 4), ped_handles=len(actors), gestures=gestures,
                vehicle_samples=follow, entity_samples=entity_samples,
                pose_samples=pose_samples, advancing_clips=len(moving_clips))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('logs', nargs='+', type=Path)
    for path in parser.parse_args().logs:
        print(path.name, inspect(path.read_text(encoding='utf-8', errors='replace')))
