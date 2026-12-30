"""Private LCS conversion stages for StoriesInstaller.exe. The ASI controls publication."""
from pathlib import Path
import hashlib
import shutil
import stat
import tempfile
import time

from tools.Assets.disc import check
from tools.Installer.lcs_disc import IMAGE, LcsDisc
from tools.Installer.lcs_media import animations, audio, particles, radar_assets, scenes, textures
from tools.Installer.lcs_models import models
from tools.Installer.lcs_runtime import host_files, runtime
from tools.Installer.lcs_tables import tables
from tools.Installer.lcs_world import world

VERSION = 'LCS-SLUS21423-3'
DISC_HASH = '9e45271f8835f6b77213c8a7ff3bd1e4307fffa9c3f4434cf8498a5a7b59c4fe'


def digest(path):
    with path.open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def move_stage(source, target, *, replace=False):
    for attempt in range(6):
        try:
            if replace:
                source.replace(target)
            else:
                source.rename(target)
            return
        except PermissionError:
            # A Windows file scanner can hold a newly written child open briefly.
            if attempt == 5 or (not replace and target.exists()):
                raise
            time.sleep(.1 * (2**attempt))


def inventory(root):
    rows = []
    for f in sorted(root.rglob('*')):
        check(not f.lstat().st_file_attributes & stat.FILE_ATTRIBUTE_REPARSE_POINT, 'Link in LCS staging')
        if f.is_dir():
            continue
        size = f.stat().st_size
        check(f.is_file() and f.stat().st_nlink == 1 and 0 < size < 2**32, 'Invalid LCS stage output')
        rows.append(f'{digest(f)} {size} {f.relative_to(root).as_posix()}\n')
    check(rows, 'Empty LCS stage')
    return ''.join(rows)


def convert(image, work, decoder):
    check(image.suffix.lower() == ".iso" and image.parent == work.parent.parent.parent and
          work.name == 'decoder' and work.parent.name == VERSION and
          work.parent.parent.name == '.install', 'Invalid LCS staging path')

    def report(label):
        print(label, flush=True)
        status = work/'status.tmp'
        status.write_text(f'{percent} {label}', encoding='ascii')
        move_stage(status, work/'status', replace=True)

    percent = 1
    report('Checking LCS US PS2 ISO')
    check(digest(image) == DISC_HASH, 'Wrong or damaged SLUS-21423 image')
    disc = LcsDisc(image)
    stages = [
        (4, 'tables', lambda out: tables(disc, out)),
        (6, 'models2', lambda out: models(disc, out, decoder, report)),
        (34, 'world', lambda out: world(disc, out, report, decoder)),
        (65, 'radar', lambda out: radar_assets(disc, work, out)),
        (66, 'animation', lambda out: (animations(disc, out, decoder), scenes(disc, out))),
        (2, 'textures', lambda out: textures(disc, out, decoder)),
        (72, 'particles', lambda out: particles(disc, out)),
        (73, 'audio', lambda out: audio(disc, out)),
        (75, 'runtime15', lambda out: runtime(disc, work, out, report)),
        (77, 'host9', lambda out: host_files(image.parents[2], work, out)),
    ]
    manifest = [VERSION+'\n']
    # Prepare the splash before the large model banks. Preserve the release
    # inventory order independently of the order in which the stages run.
    verified = {}
    for percent, key, generate in sorted(stages, key=lambda stage: stage[0]):
        report('Checking LCS ' + key)
        stamp = work/(key+'.sha256')
        stage = work/key
        if stamp.is_file() and stage.is_dir() and (rows := inventory(stage)) == stamp.read_text('ascii'):
            report('Reusing LCS ' + key)
        else:
            check(shutil.disk_usage(work).free >= 4 << 30, 'Insufficient disk space for LCS')
            report('Converting LCS ' + key)
            with tempfile.TemporaryDirectory(dir=work) as tmp:
                output = Path(tmp)/'out'
                output.mkdir()
                generate(output)
                rows = inventory(output)
                if stage.exists():
                    check(stage.is_dir() and not stage.is_junction() and not stage.is_symlink(), 'Unsafe stage')
                    move_stage(stage, Path(tmp)/'previous')
                move_stage(output, stage)
                pending = Path(tmp)/'verified'
                pending.write_text(rows, encoding='ascii')
                pending.replace(stamp)
        verified[key] = rows
    for _, key, _ in stages:
        # Keep the unmodified 8x8 source bank in the decoder cache only.
        manifest.extend(key+' '+row+'\n' for row in verified[key].splitlines()
                        if key != 'world' or not row.endswith(' models/radar.img'))
    percent = 78
    report('Checking converted LCS resources')
    (work/'files.lst').write_bytes(''.join(manifest).encode('ascii'))
