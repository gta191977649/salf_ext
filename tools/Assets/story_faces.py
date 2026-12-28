"""Bake validated original face tracks for the sandbox cast. No synthetic mouth motion."""
import json
import sys
import tempfile
import shutil
from pathlib import Path
from . import facial
from .cutscenes import ISO, DIR_RECORD, MOCAP_DIR, MOCAP_IMG, IsoView, read_inputs, isolated_importer
from .story_cast import BASE, ROOT


def convert():
    sys.path.insert(0, str(BASE.parent / 'MTA-VCS/tools'))
    import import_cutscene_actors as actors
    import check_cutscene_native as check
    binary = BASE / 'build/player/vcsconv.exe'
    data = read_inputs(ISO)
    view = IsoView(data)
    members = {name.split(b'\0')[0].decode().lower(): data[MOCAP_IMG][p*2048:(p+n)*2048]
               for p, n, name in DIR_RECORD.iter_unpack(data[MOCAP_DIR])}
    actors_with_skin = {p.stem for p in (ROOT/'model').glob('*.json') if json.loads(p.read_text())['kind'] == 'ped'}
    with tempfile.TemporaryDirectory(dir=ROOT) as work:
        shutil.copytree(ROOT / "model", Path(work) / "actors/model")
        with isolated_importer(actors, check, Path(work)):
            source, _ = facial.collect(check, view, binary, actors_with_skin, actors_with_skin)
    report = {}
    target = ROOT / 'faces'
    target.mkdir(exist_ok=True)
    if (target/'report.json').exists():
        report = json.loads((target/'report.json').read_text())
    index = BASE / 'build/sandbox/update/gtavcs/data/cutscenes.tsv'
    for row in sorted(index.read_text().splitlines(), key=lambda s: not s.startswith('JERA2')):
        key, _, _, frames, _ = row.lower().split()
        if key == 'jera1' or (len(sys.argv) > 1 and key not in sys.argv[1:]):
            continue
        folder = target / key
        clips = check.original_trees(members[key + '.anim'])
        report[key] = results = {}
        for model, clip in check.original_cast(members[key + '.cut']):
            if model not in source:
                continue
            tracks = clips[clip][1]
            if not {38, 39, 47, 48}.intersection(tracks):
                results[clip] = {'model': model, 'rig': 'no face tracks'}
                continue
            try:
                entry = facial.bake(check, source[model], tracks, (ROOT/'model'/f'{model}.dff').read_bytes(),
                                    folder, clip, frames=int(frames))
                results[clip] = dict(entry, model=model)
            except (ValueError, KeyError, AssertionError) as exc:
                results[clip] = {'model': model, 'error': str(exc)}
                print(key, model, clip, str(exc), flush=True)
        (target / 'report.json').write_text(json.dumps(report, indent=2))
        print(key, sum('validation' in r for r in results.values()), '/', len(results), flush=True)


if __name__ == '__main__':
    convert()
