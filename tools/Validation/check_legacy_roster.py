"""Development-only legacy roster migration. Requires external development assets."""
import shutil
import struct
import tempfile
from pathlib import Path

from tools.Assets import roster
from tools.Assets.vehicle_rw import CAR_DUMMIES, Rig
from .check_first_install import check_config, install
from .check_vehicles import BUILD, audit, index, report, require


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
    disc = root / roster.DEFAULT_ISO.name
    shutil.copyfile(roster.DEFAULT_ISO, disc)
    require(list(root.iterdir()) == [disc], 'Expected only the player disc')
    print(f'Installing core from isolated {disc.name}', flush=True)
    install(root, 'txd/loadsc0.txd', expected=2)
    table = root / '.install/source/vehicles.bin'
    require(not table.exists() and not (root / '.install/core.sha256').exists(), 'Published cancelled install')
    resumed = install(root)
    require('reused ' in resumed and 'reused 0' not in resumed, 'Installer did not resume')
    game = roster.GameData(roster.load_disc(disc, False))
    check_config(root, game)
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
    check_config(root, game, True)
    rows = audit(root, workspace, disc)
    path = root / 'models/gta3.img'
    original = roster.sha(path.read_bytes())
    original_dir = path.with_suffix('.dir').read_bytes()
    receipt = root / '.install/core.sha256'
    stamp = receipt.read_bytes()
    stage = root / '.install' / stamp.splitlines()[0].decode('ascii')
    require('Checking vehicle attachments' in install(root, '--legacy-vehicles'), 'Missing legacy check')
    require(original == roster.sha(path.read_bytes()), 'Unexpected change on first validation')
    disc.unlink()
    legacy = legacy_image(root, rows)
    require('Backup required' in install(root, '--legacy-vehicles', expected=1), 'Replaced existing archive without consent')
    require(roster.sha(path.read_bytes()) == legacy, 'Unapproved archive replacement')
    install(root, '--legacy-vehicles', '--repair')
    repaired = stage / 'models/gta3.img'
    directory = repaired.with_suffix('.dir')
    require(roster.sha(repaired.read_bytes()) == original, 'Staged IMG mismatch')
    require((directory if directory.exists() else path.with_suffix('.dir')).read_bytes() == original_dir,
            'Staged DIR mismatch')
    require(roster.sha(path.read_bytes()) == legacy and receipt.read_bytes() == stamp, 'Published legacy data')
    require('Staged 0' in install(root, '--legacy-vehicles', '--repair'), 'Offline staging changed files')
    report(rows, BUILD / 'vehicle-audit/first-install.csv')
    print('Core resume, cold roster, staged attachment repair and offline reuse verified')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(dir=BUILD, prefix='iso-test-') as root, \
            tempfile.TemporaryDirectory(dir=BUILD, prefix='vehicle-cache-') as work:
        check(Path(root), Path(work))
