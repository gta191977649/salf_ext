"""Cold US disc conversion and the same CGameInstaller used by the VCS menu."""
import shutil
import struct
import subprocess
import tempfile
from pathlib import Path

from tools.Assets import roster
from tools.Assets.vehicle_rw import CAR_DUMMIES, Rig
from .check_vehicles import BUILD, audit, index, report, require


def install(root, *args, expected=0):
    result = subprocess.run([BUILD / 'check_assets.exe', root, *args], capture_output=True, text=True)
    require(result.returncode == expected, f'Installer returned {result.returncode}\n'
            + result.stdout[-500:] + result.stderr[-500:])
    return result.stdout + result.stderr


def legacy_image(root, rows):
    """Remove only frames absent from the original exporter and repack the test copy."""
    path = root / 'models/gta3.img'
    image = path.read_bytes()
    entries = index(root, image)
    stripped = {r['dff'] + '.dff': r['restored'].split() for r in rows if r['restored']}
    output = bytearray(image[:min(entries.values())[0]])
    for i, (name, (start, end)) in enumerate(entries.items()):
        member = image[start:end]
        if name in stripped:
            rig = Rig(member[:12 + roster.u32(member, 4)])
            for frame in reversed(stripped.pop(name)):
                require(rig.names.pop() == frame, 'Unexpected extra attachment')
                rig.records.pop()
                rig.extensions.pop()
            member = rig.serialize()
            member += bytes(-len(member) % 2048)
        struct.pack_into('<II', output, 8 + 32 * i, len(output) // 2048, len(member) // 2048)
        output.extend(member)
    require(not stripped and image != output, 'Missing legacy test coverage')
    path.write_bytes(output)
    path.with_suffix('.dir').write_bytes(output[8:8 + len(entries) * 32])
    return roster.sha(output)


def check(root, workspace):
    disc = root / 'gtavcs.iso'
    shutil.copyfile(roster.DEFAULT_ISO, disc)
    require(list(root.iterdir()) == [disc], 'Expected only gtavcs.iso')
    print('Installing core from isolated gtavcs.iso', flush=True)
    install(root, 'txd/loadsc0.txd', expected=2)
    table = root / '.install/source/vehicles.bin'
    require(not table.exists() and not (root / 'data/install.core').exists(), 'Published cancelled install')
    resumed = install(root)
    require('reused ' in resumed and 'reused 0' not in resumed, 'Installer did not resume')
    game = roster.GameData(roster.load_disc(disc, False))
    expected = bytearray(b'VCD1')
    for i in range(game.model_count):
        base = game.model(i)
        if base and game.data[base + 16] == 6:
            chassis = roster.u32(game.data, base + 84)
            expected += struct.pack('<II', i, chassis)
            if not chassis:
                for off in CAR_DUMMIES.values():
                    expected += game.data[base + off:base + off + 12]
    require(table.read_bytes() == expected, 'Native vehicle data differs from GAME.DTZ')
    print('Rebuilding development roster with an empty cache', flush=True)
    roster.OUT = workspace
    roster.RAW = workspace / 'converted'
    roster.make(disc)
    shutil.copyfile(roster.SOURCE / 'data/peds.ide', root / 'data/peds.ide')
    roster.install(root, None)
    rows = audit(root, workspace, disc)
    path = root / 'models/gta3.img'
    original = roster.sha(path.read_bytes())
    require('Checking vehicle attachments' in install(root), 'Missing menu vehicle check')
    require(original == roster.sha(path.read_bytes()), 'Unexpected change on first validation')
    disc.unlink()
    legacy = legacy_image(root, rows)
    require('Backup required' in install(root, expected=1), 'Replaced existing archive without consent')
    require(roster.sha(path.read_bytes()) == legacy, 'Unapproved archive replacement')
    install(root, '--repair')
    require(roster.sha(path.read_bytes()) == original, 'Native repair did not reproduce pristine IMG')
    index(root, path.read_bytes())
    require('Written 0' in install(root), 'Offline repeat install changed files')
    report(rows, BUILD / 'vehicle-audit/first-install.csv')
    print('Core resume, cold roster, native attachment repair and offline reuse verified')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(dir=BUILD, prefix='iso-test-') as root, \
            tempfile.TemporaryDirectory(dir=BUILD, prefix='vehicle-cache-') as work:
        check(Path(root), Path(work))
