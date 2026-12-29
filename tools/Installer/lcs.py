"""Prepare the original LCS script without converting or mounting a world."""
import json
from pathlib import Path
import tempfile
import zipfile

from tools.Assets.disc import Disc, ROOT, check, inspect_scm, sha
from tools.Installer.lcs_disc import BOOT, IMAGE, SCRIPT

ARCHIVE = Path(r'D:\ps2_game\Grand Theft Auto - Liberty City Stories (USA) (1).zip')


def read_script(archive):
    with zipfile.ZipFile(archive) as package:
        entries = [item for item in package.infolist() if item.filename == IMAGE]
        check(len(entries) == 1 and entries[0].file_size == 4010016768, 'Expected LCS US PS2 ISO')
        with package.open(entries[0]) as stream:
            disc = Disc(archive, stream=stream, size=entries[0].file_size)
            extents = [(disc.locate(name), name) for name in ('SYSTEM.CNF', 'SLUS_214.23', 'DATA/MAIN.SCM')]
            files = {}
            for (offset, size), name in sorted(extents):
                check(0 < size <= 16 << 20, 'Invalid LCS extent')
                files[name] = disc.read(offset, size)
    check(b'SLUS_214.23' in files['SYSTEM.CNF'] and sha(files['SLUS_214.23']) == BOOT, 'Wrong LCS release')
    raw = files['DATA/MAIN.SCM']
    check(sha(raw) == SCRIPT, 'LCS script hash mismatch')
    return raw


def prepare(archive, destination):
    raw = read_script(archive)
    meta = inspect_scm(raw, title='lcs')
    check(len(meta['missions']) == 118, 'Unexpected LCS table')
    digests = b''.join(bytes.fromhex(row['sha256']) for row in meta['missions'])
    meta.update(disc='SLUS-21423', version=1, source=str(archive), boot_sha256=BOOT,
                resident_sha256=sha(raw[:8 + meta['main_size']]), table_sha256=sha(digests))
    destination.mkdir(exist_ok=True, parents=True)
    check(not destination.is_symlink() and not destination.is_junction(), 'Unsafe cache')
    with tempfile.TemporaryDirectory(dir=destination) as tmp:
        work = Path(tmp)
        (work / 'main.scm').write_bytes(raw)
        (work / 'missions.sha256').write_bytes(digests)
        (work / 'manifest.json').write_text(json.dumps(meta, indent=2), encoding='utf8')
        index = destination / 'script'
        index.mkdir(exist_ok=True)
        check(not index.is_symlink() and not index.is_junction(), 'Unsafe index')
        # The release has one immutable script. Publish its validated bytes last.
        (work / 'missions.sha256').replace(index / 'missions.sha256')
        (work / 'manifest.json').replace(destination / 'manifest.json')
        (work / 'main.scm').replace(destination / 'main.scm')
    return meta


if __name__ == '__main__':
    info = prepare(ARCHIVE, ROOT / 'build/disc/lcs')
    print(info['disc'], info['resident_sha256'], info['table_sha256'])
