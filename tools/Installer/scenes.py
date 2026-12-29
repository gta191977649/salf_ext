"""Bind PS2 MOCAPPS2 and GTA3PS2 resources to the SA cutscene actor slots."""
import json
from pathlib import Path
import re
import struct
import tempfile

import check_cutscene_native as native
import import_cutscene_actors as actors
from tools.Assets import facial
from tools.Assets.cutscenes import MOCAP_DIR, MOCAP_IMG, MEMBERS, DIR_RECORD
from tools.Assets.disc import Disc, check, sha
from tools.Assets.player_assets import DiscFile
from tools.Build import story_pack
from tools.Build.sandbox import OFFICE_MODELS


def hierarchy(mesh):
    # Use the just-converted player from this disc for missing SA skeleton nodes.
    frames, tags, _ = actors.skeleton(mesh)
    check(set(actors.BASE) <= tags.keys(), 'Player has no complete host hierarchy')
    result = {}
    for tag, index in tags.items():
        _, parent, matrix, plugins = frames[index]
        while parent >= 0 and frames[parent][0] is None:
            parent = frames[parent][1]
        result[tag] = (frames[parent][0] if parent >= 0 else None, matrix, plugins[0x253F2FE])
    return result


def source(ctx):
    iso = Disc(ctx.image)
    files = {}
    for name in (MOCAP_IMG, MOCAP_DIR, 'GTA3PS2.IMG', 'PS2/GAME.DTZ'):
        blob = iso.file(name)
        check(sha(blob) == MEMBERS[name], 'Invalid scene source ' + name)
        files[name] = blob
    return DiscFile(files)


def convert_cast(ctx, player):
    view = source(ctx)
    donor = hierarchy(player)
    actors.ROOT = ctx.work / 'actors'
    actors.donor_nodes = lambda: donor
    native.RESOURCE = ctx.work
    tempfile.tempdir = str(ctx.work)
    actors.build(view, ctx.converter)
    return view


def convert_scenes(ctx, view):
    native.RESOURCE = ctx.work
    folder = ctx.work / 'actors'
    story_pack.ROOT = folder
    story_pack.DEST = ctx.out
    source_files = dict(story_pack.members(ctx.cuts))
    rooms = [list(map(float, row.split()[2:])) for row in
             (ctx.out / 'data/maps/rooms.tsv').read_text().splitlines()]
    slots = {}
    ids = {'ped': iter(range(4763, 4804)), 'object': iter(range(3136, 3164))}
    for path in sorted((folder / 'model').glob('*.json')):
        kind = json.loads(path.read_text())['kind']
        slots[path.stem] = next(ids[kind]), kind

    groups, index = {}, []
    (ctx.out / '.install/retarget').mkdir(exist_ok=True)
    for key, text in source_files.items():
        if not key.endswith('.cut') or key == 'intro.cut':
            continue
        scene = key[:-4]
        office = scene == 'jera1'
        bindings = {clip: (slot, 'ped' if slot < 100 else 'object') for slot, clip in OFFICE_MODELS.items()}
        index.append(story_pack.pack_scene(scene, text, source_files[scene + '.dat'],
                                           bindings if office else slots, rooms, groups, len(index) // 8,
                                           office=office))
    check(len(index) == 48, 'Missing cutscene banks')
    (ctx.out / 'data/cutscenes.tsv').write_text(''.join(s.replace(' ', '\t') + '\n' for s in index), 'ascii')

    # Resolve source facial tracks before reducing the animated skeleton to SA's 32 nodes.
    directory = view.files[MOCAP_DIR]
    archive = view.files[MOCAP_IMG]
    entries = {name.rstrip(b'\0').decode().lower(): archive[off*2048:(off+n)*2048]
               for off, n, name in DIR_RECORD.iter_unpack(directory)}
    faces = {}
    meshes, _ = facial.collect(native, view, ctx.converter, facial.NAMES)
    for line in index:
        scene, block, area, frames, _ = line.lower().split()
        tracks = native.original_trees(entries[scene + '.anim'])
        for model, clip in native.original_cast(entries[scene + '.cut']):
            if model not in meshes or not {38, 39, 47, 48}.intersection(tracks[clip][1]):
                continue
            target = ctx.out / '.install/retarget' / scene / 'faces'
            raw = (folder / 'model' / (model + '.dff')).read_bytes()
            facial.bake(native, meshes[model], tracks[clip][1], raw, target, clip, frames=int(frames))
            path = target / (clip + '.dff')
            mesh = path.read_bytes()
            path.unlink()
            check(faces.setdefault(model, mesh) == mesh, 'Inconsistent facial mesh for ' + model)

    story, office = {}, {}
    for name, (count, records) in groups.items():
        bank = struct.pack('<24sI', name.encode(), count) + records
        target = office if name == 'vcoffice' else story
        target[name + '.ifp'] = struct.pack('<4sI', b'ANP3', len(bank)) + bank
    objects, peds = ['objs'], ['peds']
    for name, (slot, kind) in slots.items():
        key = f'vsc{slot}'
        if kind == 'ped':
            peds.append(f'{slot}, {key}, {key}, CIVMALE, STAT_SENSIBLE_GUY, man, 0, 0, man, 1,4, '
                        'PED_TYPE_GEN, VOICE_GEN_MALE01, VOICE_GEN_MALE01')
        else:
            objects.append(f'{slot}, {key}, {key}, 100.0, 0')
        for ext in ('.dff', '.txd'):
            data = (folder / 'model' / (name + ext)).read_bytes()
            story[key + ext] = faces.get(name, data) if ext == '.dff' else data
    for slot, clip in OFFICE_MODELS.items():
        key = f'vsc{slots[clip][0]}'
        for ext in ('.dff', '.txd'):
            office[f'office{slot}' + ext] = story[key + ext]
    (ctx.out / 'data/maps/story.ide').write_text('\n'.join(objects + ['end'] + peds + ['end', '']), 'ascii')
    import renderware
    renderware.img(ctx.out / 'models/story.img', sorted(story.items()))
    return office
