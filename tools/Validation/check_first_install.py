"""Isolated native US disc conversion. Never write development assets to the test package."""
import argparse
import csv
import hashlib
import os
import shutil
import struct
import subprocess
import tempfile
import zlib
from pathlib import Path

from tools.Build.mission_pack import embedded_files
from tools.Assets.disc import ISO, ROOT, Disc, check as require, u32

BUILD = ROOT / 'build'
CORE_FILE_COUNT = 1538  # Includes the decoded end-of-game theme.


class GameData:
    def __init__(self, disc):
        self.data = zlib.decompress(disc.file('PS2/GAME.DTZ'))
        self.model_count = u32(self.data, 56)

    def model(self, i):
        return u32(self.data, u32(self.data, 60) + 4 * i)


def install(root, *args, expected=0):
    result = subprocess.run([BUILD / 'check_assets.exe', root, *args], capture_output=True, text=True)
    require(result.returncode == expected, f'Installer returned {result.returncode}\n'
            + result.stdout[-500:] + result.stderr[-500:])
    return result.stdout + result.stderr


def check_config(root, game, roster_ready=False):
    """Compare every consumed field to the original US compiled tables."""
    base = root / 'data'
    data = game.data

    def rows(name, ids):
        table = [line.split() for line in (base / name).read_text('ascii').splitlines()]
        require([int(r[0]) for r in table] == list(ids), f'Unexpected {name} IDs')
        return {int(r[0]): r[1:] for r in table}

    def floats(values):
        return b''.join(struct.pack('<f', float(x)) for x in values)

    weapon_base = u32(data, u32(data, 0xc0) + 4)
    for i, row in rows('weapon.dat', range(40)).items():
        p = weapon_base + i * 112
        require(len(row) == 8 and int(row[0]) == u32(data, p+4)
                and floats([row[1]]) == data[p+8:p+12]
                and list(map(int, row[2:])) == [struct.unpack_from('<i', data, p+k)[0]
                                                for k in (12,16,20,24,96,104)], f'Weapon {i}')

    configs = rows('vehicles.tsv', range(170, 281))
    handling = rows('../.install/source/handling.ps2', range(170, 281))
    for i, row in configs.items():
        m = game.model(i)
        require(len(row) == 7 and data[m+16] == 6
                and row[0].encode() == data[m+344:m+352].split(b'\0')[0]
                and int(row[1]) == u32(data, m+84) and floats(row[2:4]) == data[m+88:m+96]
                and list(map(int, row[4:])) == [struct.unpack_from('<h', data, m+624)[0], data[m+626],
                                                struct.unpack_from('<b', data, m+629)[0]], f'IDE {i}')
        h = u32(data, m+56)
        fields = (188,192,72,76,80,84,88,96,100,104,108,112,196,200)
        params = handling[i]
        require(len(params) == 35 and floats(params[:14]) == b''.join(data[h+k:h+k+4] for k in fields)
                and bytes(map(int, params[14:17])) == data[h+92:h+95]
                and floats(params[17:]) == data[h:h+72], f'Handling {i}')
    if roster_ready:
        slots = {int(i): int(j) for i,j,k in map(str.split, (root/'data/models.tsv').read_text().splitlines())
                 if k == 'vehicle'}
        ide = {int(r[0]): r for line in (root/'data/vehicles.ide').read_text('latin1').splitlines()
               if (r := line.split(','))[0].isdigit()}
        require(len(slots) == (111 if (root / '.install/runtime.lst').is_file() else 109), 'Vehicle roster count')
        for i, slot in slots.items():
            row = ide[slot]
            require(row[2] == f'vcs{i}' and row[5] == configs[i][0] and row[8] == configs[i][5],
                    f'Native vehicle slot {slot} not bound to VCS {i}')
    print('Verified 40 PS2 weapons, 111 vehicle definitions and 111 handling records including gear ratios',
          flush=True)


def check_effects(root, disc, game):
    """Compare SA bank entries to the US SDT/VAG records and SLUS idle table."""
    bank = (root / 'audio/sfx/VCS').read_bytes()
    require(len(bank) >= 4804 and u32(bank, 0) == 369, 'Invalid SA gameplay sound bank')
    index = 0
    offset = 0
    ranges = {}
    for number in (0, *range(4, 26), 30, 35):
        prefix = f'AUDIO/SET{number // 10}/SFX{number}_PS.'
        directory = disc.file(prefix + 'SDT')
        samples = disc.file(prefix + 'RAW')
        ranges[number] = (index, len(directory) // 12)
        for pos, length, hz in struct.iter_unpack('<III', directory):
            record = samples[pos:pos + length]
            require(record[:4] == b'VAGp' and struct.unpack_from('>II', record, 12) == (length - 48, hz),
                    f'Invalid original VAG {index}')
            flags = record[49::16]
            frames = next((i + (flag != 7) for i, flag in enumerate(flags) if flag & 1), len(flags))
            loop = flags[:frames].rfind(b'\x06')
            entry = struct.unpack_from('<IiHh', bank, 4 + 12 * index)
            require(entry == (offset, loop * 28 if loop >= 0 else -1, hz, 0), f'PS2 SFX entry {index}')
            offset += frames * 56
            index += 1
    require(index == 369 and offset + 4804 == len(bank), 'Truncated PCM bank')
    require(hashlib.sha256(bank).hexdigest() == '68fd901da8c5ae3a31734a9081e8e3b8b8cca0e864af9ea22e25bf2fefe66793',
            'Unexpected SLUS-21590 gameplay PCM')
    elf = disc.file('SLUS_215.90')
    lines = (root / 'data/vehaudio.dat').read_text('ascii').splitlines()
    for model, line in zip(range(170, 281), lines, strict=True):
        p = game.model(model)
        rev, near, horn, pitch, siren, frequency = struct.unpack_from('<6I', game.data, p + 0x284)
        idle = u32(elf, 0x4a9538 - 0xff000 + 8 * (near - 4)) if 4 <= near <= 25 else 0
        expected = [model, rev, idle, near, *ranges[near], horn, pitch, siren, frequency]
        require(list(map(int, line.split())) == expected, f'Vehicle audio {model}')
    print('Verified 369 effects and 111 vehicle audio mappings against SLUS-21590', flush=True)


def check_colours(root, game):
    data = game.data
    lines = (root / 'data/carcols.dat').read_text('ascii').splitlines()
    require(lines[0] == 'col' and lines[129:131] == ['end', 'car'] and lines[-1] == 'end', 'Car sections')
    palette = [bytes(map(int, line.partition('#')[0].split(','))) for line in lines[1:129]]
    expected = {}
    for i in range(170, 281):
        p = game.model(i)
        count = data[p + 0x161]
        if count:
            expected[u32(data, p + 8)] = p
    pairs = 0
    for row in lines[131:-1]:
        name, *values = row.split(',')
        p = expected.pop(zlib.crc32(name.upper().encode('ascii')) ^ 0xffffffff)
        require(len(values) == 2 * data[p + 0x161], name)
        for j, value in enumerate(values):
            slot = data[p + 0x163 + j]
            start = (u32(data, 0x90) + 3 * (slot + 128) if slot < 240 else p + 0x177 + 3 * (slot - 240))
            require(0 <= int(value) < 128 and palette[int(value)] == data[start:start+3], name)
        pairs += len(values) // 2
    require(not expected and pairs == 552, 'Incomplete vehicle colours')
    print('Verified 552 vehicle colour pairs including local RGB slots', flush=True)


def check_water(root, data):
    table = u32(data, 0xa8)
    fine = data[table + 4108:table + 20492]
    heights = struct.unpack_from('<48f', data, u32(data, table + 4))
    grid = [None] * len(fine)
    lines = (root / 'data/water.dat').read_text('ascii').splitlines()
    require(lines[0] == 'processed' and len(lines) == 213, 'Water inventory')
    for line in lines[5:]:
        fields = list(map(float, line.split()))
        require(len(fields) == 29 and fields[-1] == 1, 'Water record')
        x, y, z, right, top = fields[0], fields[1], fields[2], fields[7], fields[15]
        for i in range(int(x + 2448) // 32, int(right + 2448) // 32):
            for j in range(int(y + 2048) // 32, int(top + 2048) // 32):
                require(0 <= i < 128 and 0 <= j < 128 and grid[128*i+j] is None, 'Overlapping water')
                grid[128*i+j] = z
    require(grid == [None if i & 128 else heights[i] for i in fine], 'Changed water coverage')
    print('Verified all 16384 fine water cells', flush=True)


def check_streams(root, disc, game):
    start, size = disc.locate('GTA3PS2.IMG')
    cursor = 0
    resources = {}
    with (root / '.install/streams.tsv').open(encoding='ascii', newline='') as index, disc.path.open('rb') as source:
        source.seek(start)
        for row in csv.DictReader(index, delimiter='\t'):
            length = 2048 * int(row['sectors'])
            require(int(row['sector']) * 2048 == cursor and 0 < length <= size - cursor, 'Broken stream extent')
            data = source.read(length)
            require(hashlib.sha256(data).hexdigest() == row['sha256'], f'Stream digest at {cursor}')
            cursor += length
            if row['type'] != 'unindexed':
                key = row['type'], int(row['id'])
                require(key not in resources and int(row['bytes']) == u32(data, 8), str(key))
                resources[key] = row
    require(cursor == size and len(resources) == 1682, 'Inconsistent GTA3PS2.IMG coverage')
    expected = {}
    unbound = {}
    aliases = {}
    if (root / '.install/runtime.lst').is_file():
        slots = {int(i): int(j) for i, j, _ in map(str.split, (root / 'data/models.tsv').read_text().splitlines())}
        for filename in ('vehicles.ide', 'default.ide', 'peds.ide'):
            for line in (root / 'data' / filename).read_text('latin1').splitlines():
                fields = [v.strip() for v in line.split(',')]
                if len(fields) > 2 and fields[0].isdigit() and fields[2].startswith('vcs') and fields[2][3:].isdigit():
                    i = int(fields[2][3:])
                    require(slots.get(i) == int(fields[0]) and i not in aliases, f'Invalid IDE binding {i}')
                    aliases[i] = fields[1].lower()
        require(len(aliases) == len(slots) == 310, 'Missing IDE bindings')
    with (root / '.install/roster.tsv').open(encoding='ascii', newline='') as roster:
        for row in csv.DictReader(roster, delimiter='\t'):
            i = int(row['id'])
            model = game.model(i)
            txd = int(row['texture'])
            if i == 15:
                pool = u32(game.data, 0x60)
                tx = u32(game.data, pool) + 28 * txd
                require(row['stream'] == 'special01' and resources['extra', 0]['name'] == 'special01'
                        and game.data[tx+8:tx+18] == b'special01\0', 'Wrong named character')
            require(model and int(row['key']) == u32(game.data, model + 8) and
                    int(row['type']) == game.data[model + 16] and (i == 15 or txd == u32(game.data, model + 28) >> 16),
                    f'Invalid model record {i}')
            if row['status'] != 'converted':
                unbound[i] = row['status']
                continue
            source = ('extra', 0) if i == 15 else ('mdl', i)
            require(source in resources and ('xtx', txd) in resources, f'Unindexed model {i}')
            expected[aliases.get(i, row['model']) + '.dff'] = 16
            expected[f'vcs{i}.txd'] = 22
    require(unbound == {365: 'no-geometry', 369: 'no-stream'}, 'Review changed source inventory')
    require(('mdl', 369) not in resources and ('xtx', 316) not in resources, 'Unexpected sea mine stream')
    with disc.path.open('rb') as image:
        image.seek(start + int(resources['mdl', 365]['sector']) * 2048)
        chunk = image.read(2048)
        geo = u32(chunk, u32(chunk, 32) + 20)
        require(chunk[geo+32:geo+56] == b'\xaa' * 24, 'Review FINGERS native geometry')
    directory = (root / 'models/gta3.dir').read_bytes()
    with (root / 'models/gta3.img').open('rb') as archive:
        magic, count = struct.unpack('<4sI', archive.read(8))
        require(magic == b'VER2' and count == len(expected) == 620 and len(directory) == count * 32 and
                archive.read(len(directory)) == directory, 'IMG/DIR mismatch')
        sector = (8 + len(directory) + 2047) // 2048
        for pos, blocks, packed, raw in struct.iter_unpack('<IHH24s', directory):
            name = raw.partition(b'\0')[0].decode('ascii')
            require(pos == sector and blocks and not packed, f'Bad archive extent {name}')
            archive.seek(pos * 2048)
            member = archive.read(blocks * 2048)
            end = u32(member, 4) + 12
            require(len(member) == blocks * 2048 and 12 < end <= len(member) and not any(member[end:])
                    and u32(member, 0) == expected.pop(name), f'Invalid RW entry {name}')
            sector += blocks
        require(not expected and not archive.read(1), 'Unexpected IMG contents')
    print(f'Verified all {len(resources)} PS2 stream digests and {count} PC archive entries', flush=True)


def check_receipt(root, disc, isolated=True):
    receipt = (root / '.install/core.sha256').read_bytes()
    version, *records = receipt.decode('ascii').splitlines()
    manifest = root / '.install/runtime.lst'
    runtime = set()
    if manifest.is_file():
        edition, *outputs = manifest.read_text('ascii').splitlines()
        runtime = set(outputs)
        require(edition == 'VCS-SLUS21590-runtime-4' and len(runtime) == len(outputs), 'Wrong runtime inventory')
        require({'models/city.img', 'models/baxter.img', 'models/story.img', 'anim/ped.ifp',
                 'data/maps/index.json', 'data/objects.tsv', 'data/models.tsv'} <= runtime, 'Missing runtime files')
        require(len([s for s in outputs if s.endswith('/actors.bin')]) == 48, 'Incomplete cast inventory')
        runtime.add('.install/runtime.lst')
    require(version == 'VCS-SLUS21590-core-15' and len(records) == CORE_FILE_COUNT + len(runtime), 'Wrong inventory')
    paths = set()
    for row in records:
        name, size, digest = row.split()
        path = root / name
        require(path.resolve().is_relative_to(root) and name not in paths, name)
        paths.add(name)
        with path.open('rb') as source:
            require(path.stat().st_size == int(size) and hashlib.file_digest(source, 'sha256').hexdigest() == digest, name)
    require('data/paths/traffic.dat' in paths, 'Missing converted PS2 traffic')
    require('audio/THEME.wav' in paths, 'Missing end-of-game theme in receipt')
    require(runtime <= paths, 'Runtime outputs missing from receipt')
    if isolated:
        actual = {p.relative_to(root).as_posix() for p in root.rglob('*') if p.is_file()}
        require(actual == paths | {'.install/core.sha256', ISO.name}, 'Unexpected installation files')
    require(not (root / '.install' / version).exists(), 'Staging residue')
    require((root / 'data/main.scm').read_bytes() == disc.file('MAIN.SCM'), 'Changed SCM')
    require((root / 'text/american.gxt').read_bytes() == disc.file('AMERICAN.GXT'), 'Changed GXT')
    print(f'Verified {len(paths)} native outputs and original SCM/GXT', flush=True)
    return receipt


def check_host():
    with tempfile.TemporaryDirectory(dir=BUILD, prefix='iso-test-') as folder:
        profile = Path(folder)
        pack = profile / 'MPACK/MPACK4'
        install(profile, '--prepare-host')
        install(profile, '--prepare-host')
        for name, data in embedded_files().items():
            require((pack / name).read_bytes() == data, name)
        script = pack / 'SCR.SCM'
        script.write_bytes(b'other pack')
        require('MPACK4 conflict' in install(profile, '--prepare-host', expected=1)
                and script.read_bytes() == b'other pack', 'Modified another pack')
        print('Verified MPACK4 bootstrap, repeat install and conflict handling', flush=True)


def check(root, core_only):
    image = root / ISO.name
    missing = install(root, expected=1)
    require(ISO.name in missing and r'update\gtavcs' in missing, 'Missing player disc instructions')
    shutil.copyfile(ISO, image)
    require([p for p in root.rglob('*') if p.is_file()] == [image], 'Expected only the player disc')
    print('Installing from isolated US disc copy', flush=True)
    install(root, 'txd/loadsc0.txd', expected=2)
    receipt = root / '.install/core.sha256'
    require(not receipt.exists() and not (root / 'data/main.scm').exists(), 'Published cancelled install')
    resumed = install(root) if core_only else install(root, '--full')
    require('reused ' in resumed and 'reused 0' not in resumed, 'Installer did not resume')
    disc = Disc(image)
    clean = verify_output(root, disc, True)
    if not core_only:
        require((root / '.install/runtime.lst').is_file(), 'Core alone is not a complete install')
    check_recovery(root, image, receipt, clean, core_only)


def verify_output(root, disc, isolated):
    game = GameData(disc)
    check_streams(root, disc, game)
    check_config(root, game, (root / '.install/runtime.lst').is_file())
    check_effects(root, disc, game)
    check_colours(root, game)
    check_water(root, game.data)
    default = disc.file('SLUS_215.90')[0x3aa4a0:0x3aa4a8]
    require((root / '.install/mission-audio.dat').read_bytes() == default + disc.file('AUDIO/M_LOOKUP.BIN') and
            (root / 'audio' / (default.rstrip(b'\0').decode('ascii') + '.wav')).is_file(),
            'Invalid PS2 mission audio index or default sample')
    require((root / 'data/fonts.dat').read_bytes() == game.data[0x175200:0x175200 + 195 * 14],
            'PS2 GameText glyph metrics changed')
    from tools.Validation.check_traffic import check_traffic
    check_traffic(root, disc)
    from tools.Assets.animation_styles import associations
    expected = ''.join(row.row() for row in associations(game.data))
    require((root / 'data/vcposes.tsv').read_text('ascii') == expected, 'Changed animation associations')
    for label in ('opcodes.txt', 'opcode_aliases.txt'):
        require((root / 'data' / label).read_bytes() == (BUILD / label).read_bytes(), label)
    return check_receipt(root, disc, isolated)


def check_recovery(root, image, receipt, clean, core_only):
    offline = image.rename(root / 'offline.bin')
    require('Written 0' in install(root), 'Offline reuse changed files')
    path = root / 'data/map.zon'
    original = path.read_bytes()
    stamp = path.stat()
    damaged = bytes([original[0] ^ 1]) + original[1:]
    path.write_bytes(damaged)
    os.utime(path, ns=(stamp.st_atime_ns, stamp.st_mtime_ns))
    require(ISO.name in install(root, expected=1), 'Accepted same-size damage')
    offline.rename(image)
    require('Backup required' in install(root, expected=1) and path.read_bytes() == damaged, 'Unapproved repair')
    install(root, '--repair', 'Verifying published files', expected=2)
    require(path.read_bytes() == damaged and receipt.read_bytes() == clean, 'Interrupted commit failed to roll back')
    require('Written 0,' in install(root, '--repair'), 'Expected staged repair reuse')
    require(path.read_bytes() == original and receipt.read_bytes() == clean, 'Unexpected repair content')
    require(any(p.read_bytes() == damaged for p in (root / '.backups').glob('*/data/map.zon')), 'Missing backup')
    print('Verified cancellation, resume, offline reuse, damage detection and repair', flush=True)
    if core_only:
        roster = root / '.install/roster.tsv'
        roster.unlink()
        require('Written 1,' in install(root) and receipt.read_bytes() == clean, 'Native roster repair failed')
        print('Rebuilt missing model index from the disc without a legacy roster', flush=True)
        legacy = root / 'data/install.core'
        legacy.write_text('VCS-SLUS21590-core-13\n', encoding='ascii')
        receipt.unlink()
        require('Backup required' in install(root, expected=1), 'Unapproved legacy upgrade')
        require(f'Written {CORE_FILE_COUNT}, reused 0' in install(root, '--repair'), 'Legacy outputs reused')
        require(receipt.read_bytes() == clean and not legacy.exists() and
                any((root / '.backups').glob('*/data/install.core')), 'Legacy upgrade mismatch')
        print('Verified full legacy rebuild and archived previous receipt', flush=True)
    else:
        result = subprocess.run([BUILD / 'check_assets.exe', '--runtime', root])
        if result.returncode:
            raise SystemExit(result.returncode)


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument('--core-only', action='store_true')
    modes.add_argument('--installed', action='store_true')
    args = parser.parse_args()
    if args.installed:
        print(f'Checking against {ISO}', flush=True)
        verify_output(BUILD / 'sandbox/update/gtavcs', Disc(ISO), False)
        raise SystemExit(0)
    check_host()
    with tempfile.TemporaryDirectory(dir=BUILD, prefix='iso-test-') as folder:
        check(Path(folder), args.core_only)
