"""Build the sandbox's dynamic SA cast archive from the local VCS motion cache."""
import json
import math
import re
import struct
import sys
from pathlib import Path

import numpy as np

from tools.Assets.story_cast import BASE, ROOT
from tools.Assets.cutscenes import digest

DEST = BASE / 'build/sandbox/update/gtavcs'


def members(cuts=None):
    cuts = cuts or DEST / 'anim/cuts.img'
    with cuts.open('rb') as img:
        for sector, size, name in struct.iter_unpack('<II24s', cuts.with_suffix('.dir').read_bytes()):
            key = name.rstrip(b'\0').decode().lower()
            if key.endswith(('.cut', '.dat')):
                img.seek(sector * 2048)
                yield key, img.read(size * 2048).rstrip(b'\0').decode()


def sample_root(track, timing, offset):
    times, keys = track
    keys = keys.astype(float)
    signs = np.sign((keys[1:, :4] * keys[:-1, :4]).sum(axis=1))
    keys[1:, :4] *= np.cumprod(np.where(signs < 0, -1., 1.))[:, None]
    curve = np.column_stack([np.interp(timing, times, col) for col in keys.T])
    curve[:, 4:] += offset
    curve[:, :4] /= np.linalg.norm(curve[:, :4], axis=1, keepdims=True)
    x, y, z, w = curve[:, :4].T
    angles = np.degrees(np.column_stack([
        np.arctan2(2*(w*x+y*z), 1-2*(x*x+y*y)),
        np.arcsin(np.clip(2*(w*y-z*x), -1, 1)),
        np.arctan2(2*(w*z+x*y), 1-2*(y*y+z*z))]))
    if not np.isfinite(angles).all() or not np.isfinite(curve).all():
        raise ValueError('nonfinite cast transform')
    return np.column_stack([curve[:, 4:], angles]).astype('<f4').tobytes()


def pack_scene(scene, cut, camera, slots, rooms, groups, group, *, office=False):
    from check_cutscene_native import roots, read_dff, read_ifp
    offset = [float(v) for v in re.search(r'offset.*', cut)[0].split()[1:]]
    distance, area, radius = min((math.dist(offset, r[1:4]), int(r[0]), r[4]) for r in rooms)
    if distance > radius:
        area = 0
    models = re.search(r'(?ims)^model\s*$(.*?)^end\b', cut)[1]
    pairs = [tuple(line.lower().replace(' ', '').split(',')[1:3]) for line in models.splitlines()
             if ',' in line and not line.startswith('#')]
    length = float(camera.split(';')[2].replace('f', '').strip(', \t\n\r').split(',')[-10])
    frames = int(length * 60 + .5) + 1
    if scene == 'jera1' and not office:
        return f'JERA1 vcoffice {area} {frames} {len(pairs)}'
    motion = ROOT / 'motion'
    tracks = roots(motion / f'{scene}.bin')
    anim = read_ifp(motion / f'{scene}.ifp')
    timing = np.arange(frames)*2.
    block = 'vcoffice' if office else f'vcsgrp{group}'
    bank = bytearray()
    poses = bytearray(struct.pack('<4sII', b'ACT2', frames, len(pairs)))
    included = set()
    for model, clip in pairs:
        slot, kind = slots[model]
        if len(clip) >= 16:
            raise ValueError(clip)
        duration = max(int(s[-1, 4]) for s in anim[clip].values())
        poses += struct.pack('<I16sI', slot, clip.encode(), duration)
        poses += sample_root(tracks[clip], timing, offset)
        if kind != 'ped' or clip in included:
            continue
        tags = read_dff(ROOT / 'model' / f'{model}.dff', 'ped')
        rows = {tag: row for tag, row in anim[clip].items() if tag in tags}
        if len(rows) != len(tags):
            raise ValueError((scene, model, len(rows), len(tags)))
        included.add(clip)
        bank += struct.pack('<24sIII', (clip if office else scene + '_' + clip).encode(), len(rows), sum(s.nbytes for s in rows.values()), 1)
        for tag, s in rows.items():
            bank += struct.pack('<24sIII', f'bone_{tag}'.encode(), 4 if s.shape[1] == 8 else 3,
                                len(s), tag) + s.tobytes()
    target = DEST / '.install/retarget' / scene
    target.mkdir(exist_ok=True)
    (target / 'actors.bin').write_bytes(poses)
    entries = groups.setdefault(block, [0, bytearray()])
    entries[0] += len(included)
    entries[1] += bank
    return f'{scene.upper()} {block} {area} {frames} {len(pairs)}'


def install_face_tracks():
    """Keep one verified copy of each baked FAC1 track in the runtime pack."""
    merged = {}
    report = ROOT / 'faces/report.json'
    if not report.exists():
        return merged
    scenes = json.loads(report.read_text())
    pending = []
    for key, clips in scenes.items():
        for clip, info in clips.items():
            if 'validation' not in info:
                continue
            if not all(re.fullmatch(r'[a-zA-Z0-9_]+', name) for name in (key, clip)):
                raise ValueError('Invalid face track name')
            folder = ROOT / 'faces' / key
            out = DEST / '.install/retarget' / key / 'faces'
            mesh = (folder / (clip + '.dff')).read_bytes()
            if merged.setdefault(info['model'], mesh) != mesh:
                raise ValueError('inconsistent facial skin for ' + info['model'])
            source = folder / (clip + '.bin')
            target = out / source.name
            if source.resolve() != source or target.resolve() != target:
                raise ValueError('Unexpected face track link')
            if source.is_file():
                info['track_sha256'] = digest(source)
                pending.append((source, target, info['track_sha256']))
            elif not target.is_file() or digest(target) != info.get('track_sha256'):
                raise ValueError(f'Rebuild face tracks for {key} with tools.Assets.story_faces')
    if pending:
        # Commit the record before moving any track. A retry can use either location.
        temporary = report.with_suffix('.json.tmp')
        temporary.write_text(json.dumps(scenes, indent=2))
        temporary.replace(report)
        for source, target, expected in pending:
            target.parent.mkdir(parents=True, exist_ok=True)
            if target.is_file() and digest(target) == expected:
                source.unlink()
            else:
                source.replace(target)
    return merged


def build():
    sys.path.insert(0, str(BASE.parent / 'MTA-VCS/tools'))
    archive, slots = {}, {}
    merged = install_face_tracks()
    objects, peds = ['objs'], ['peds']
    ids = {'ped': iter(range(4763, 4804)), 'object': iter(range(3136, 3164))}
    for asset in sorted((ROOT / 'model').glob('*.json')):
        kind = json.loads(asset.read_text())['kind']
        slot = next(ids[kind])
        slots[asset.stem] = slot, kind
        name = f'vsc{slot}'
        prefix = f'{slot}, {name}, {name}, '
        if kind == 'ped':
            peds.append(prefix + 'CIVMALE, STAT_SENSIBLE_GUY, man, 0, 0, man, 1,4, PED_TYPE_GEN, '
                        'VOICE_GEN_MALE01, VOICE_GEN_MALE01')
        else:
            objects.append(prefix + '100.0, 0')
        for ext in ('.dff', '.txd'):
            archive[name + ext] = (merged[asset.stem] if ext == '.dff' and asset.stem in merged
                                   else asset.with_suffix(ext).read_bytes())
    data = DEST / 'data'
    rooms = [list(map(float, r.split()[2:])) for r in (data/'maps/rooms.tsv').read_text().splitlines()]
    source = dict(members())
    # SA has a finite anim-block table. Share a block between eight scenes and
    # namespace animation names because the same actors appear across scenes.
    groups = {}
    index = []
    for key, text in source.items():
        if key.endswith('.cut') and key != 'intro.cut':
            index.append(pack_scene(key[:-4], text, source[key[:-4]+'.dat'], slots, rooms,
                                    groups, len(index) // 8))
    for block, (count, entries) in groups.items():
        bank = struct.pack('<24sI', block.encode(), count) + entries
        archive[f'{block}.ifp'] = struct.pack('<4sI', b'ANP3', len(bank)) + bank
    if len(index) != 48:
        raise ValueError('incomplete story scene index')
    img = bytearray(2048 * ((8+32*len(archive)+2047)//2048))
    struct.pack_into('<4sI', img, 0, b'VER2', len(archive))
    for i, (name, blob) in enumerate(archive.items()):
        struct.pack_into('<IHH24s', img, 8+i*32, len(img)//2048, (len(blob)+2047)//2048, 0, name.encode())
        img += blob
        img += bytes(-len(img) % 2048)
    (DEST/'models/story.img').write_bytes(img)
    (data/'maps/story.ide').write_text('\n'.join(objects + ['end'] + peds + ['end', '']))
    (data/'cutscenes.tsv').write_text('\n'.join(row.replace(' ', '\t') for row in index)+'\n')
    dat = (data/'gta_vcs.dat').read_text()
    entry = r'IDE UPDATE\GTAVCS\DATA\MAPS\BAXTER.IDE'
    dat = dat.replace(r'IMG MODELS\CUTSCENE.IMG', r'IMG UPDATE\GTAVCS\MODELS\STORY.IMG')
    dat = dat.replace(entry, entry + '\n' + entry.replace('BAXTER', 'STORY'))
    (data/'story.dat').write_text(dat)
    print(len(index), 'scenes,', len(slots), 'models,', len(archive), 'archive entries')


if __name__ == '__main__':
    build()
