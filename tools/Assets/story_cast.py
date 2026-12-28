"""Stage the supplied USA disc's native cutscene cast and motion banks in an isolated development cache."""
import json
import sys
import tempfile
from pathlib import Path
from .cutscenes import BASE, ISO, MEMBERS, IsoView, digest, isolated_importer, read_inputs

ROOT = BASE / 'build/story-cast'


def convert():
    sys.path.insert(0, str(BASE.parent / 'MTA-VCS/tools'))
    import import_cutscene_actors as actors
    import check_cutscene_native as check
    binary = (BASE / 'build/player/vcsconv.exe').resolve(strict=True)
    inputs = dict(MEMBERS)
    for f in (binary, Path(actors.__file__), Path(__file__)):
        inputs[f.name] = digest(f)
    manifest = ROOT / 'manifest.json'
    if manifest.exists():
        report = json.loads(manifest.read_text())
        if report['inputs'] == inputs and all((ROOT / k).is_file() and digest(ROOT / k) == h
                                               for k, h in report['files'].items()):
            return
    disc = IsoView(read_inputs(ISO))
    ROOT.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=ROOT) as work:
        scratch = Path(work)
        with isolated_importer(actors, check, scratch):
            actors.build(disc, binary)
        files = {}
        for asset in (scratch / 'actors').rglob('*'):
            if asset.is_file():
                relative = asset.relative_to(scratch / 'actors')
                dest = ROOT / relative
                dest.parent.mkdir(parents=True, exist_ok=True)
                files[relative.as_posix()] = digest(asset)
                asset.replace(dest)
        manifest.write_text(json.dumps(dict(inputs=inputs, files=files), indent=2))


if __name__ == '__main__':
    convert()
