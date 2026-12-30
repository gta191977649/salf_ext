"""Publish one editable SA load list after the disc converter has verified its base."""
import hashlib
from pathlib import Path

from tools.Installer import handling, model_slots, vehicle_slots, radio
from tools.Installer.model_names import bind, rename_text, rewrite_img

COMMON = dict(HANDLING='data/handling.cfg', DEFAULT='data/default.dat', WATER='data/water.dat', MAIN_SCM='data/main.scm',
              MISSION_INDEX='data/script/missions.sha256', HOST_GTA3_INDEX='.install/host/gta3.dir',
              HOST_INTERIOR_INDEX='.install/host/gta_int.dir', MODEL_BINDINGS='data/maps/models.tsv',
              SPLASHES='txd', TIMECYCLE='data/timecyc.dat', INFO_ZONE='data/info.zon',
              MAP_ZONE='data/map.zon', PATHS='data/paths', CARCOLS='data/carcols.dat',
              AUDIO='audio', SFX='audio/sfx', ANIM='anim', RADAR='data/radar.tsv')
VCS = dict(SPEECH='.install/speech.txt', RESIDENT_SPEECH='.install/resident-speech.txt',
           MISSION_AUDIO='.install/mission-audio.dat', PED_IFP='anim/ped.ifp', OBJECT='data/object.dat', GAME_TEXT='text/american.gxt',
           PARTICLES='models/vcparticle.txd', FONTS='data/fonts.dat', FONT_TXD='models/fonts.txd',
           HUD='models/hud.txd', ICONS='models/vcsicons.txd', EMPIRE_HUD='models/emphud.txd',
           WEATHER='data/weather.dat', EMPIRE='data/empire.dat', SITES='data/maps/empire.dat',
           BUILDINGS='data/maps/buildings.dat', ROOMS='data/maps/rooms.tsv', SHELLS='data/maps/shells.tsv',
           ENEX='data/maps/enex.tsv', MODEL_TABLE='data/models.tsv', MODEL_KEYS='data/modelkeys.tsv',
           SCRIPT_COL='data/scriptcol.dat', OBJECTS='data/objects.tsv', WEAPONS='data/weapon.dat', VEHICLES='data/vehicles.tsv',
           POSES='data/vcposes.tsv', CUTSCENES='data/cutscenes.tsv', RETARGET='.install/retarget',
           LINES='text/lines.tsv', SOLDIER='text/soldier.tsv', RADIO_NAMES='text/radio-names.txt',
           EFFECTS='audio/sfx/VCS', VEHICLE_AUDIO='data/vehaudio.dat', DEBUG_DATA='data')
LCS = dict(OBJECT='data/object.dat', WEAPONS='data/weapon.dat', FERRY='data/maps/ferry.dat',
           ICONS='models/lcsicons.txd', RADAR_ICONS='data/lcsicons.tsv',
           BOOT_SCM='.install/host/scr.scm', BOOT_TEXT='.install/host/text.gxt',
           GAME_TEXT='text/english.gxt', PARTICLES='models/lcparticle.txd', NAV_ZONE='data/navig.zon',
           OUTFITS='data/outfits.tsv', ENTITIES='data/maps/entities.tsv', PED_MODELS='data/pedmodels.tsv',
           BUILDINGS='data/maps/bindings.tsv', VEHICLES='data/vehicles.tsv', ROSTER='.install/roster.tsv')


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def check_legacy_lcs(root):
    """Accept only a generated list, including the previous slot and weapon upgrades."""
    live = root / 'data/gta.dat'
    receipt = root / '.install/package.sha256'
    if not live.exists() or not receipt.exists():
        return
    records = receipt.read_text('ascii').splitlines()
    if records[0] not in ('STORIES 1 LCS', 'STORIES 2 LCS'):
        return
    stock = root / '.install/stock.dat'
    if f'{digest(stock)} {stock.stat().st_size} .install/stock.dat' not in records:
        raise ValueError('Custom LCS stock manifest preserved')
    lines = stock.read_text('ascii').splitlines()
    if not any(s.startswith('#STORIES WEAPONS ') for s in lines):
        lines.insert(1, '#STORIES WEAPONS UPDATE\\' + root.name.upper() + '\\DATA\\WEAPON.DAT')
    current = live.read_text('ascii').splitlines()
    normalized = [line.replace('\\MAPS\\SLOTS\\', '\\MAPS\\') for line in current]
    if current != stock.read_text('ascii').splitlines() and normalized != lines:
        raise ValueError(f'Custom manifest preserved in {live}. Merge the new LCS map lists before upgrading.')


TRANSIT = 'data/paths/transit.dat'


def lcs_transit(root, stage):
    """Decode SLUS-21423 train paths and ferry loading markers from GAME.DTZ."""
    from tools.Installer.lcs_disc import fields, u32
    from tools.Installer.model_names import game_data
    game = game_data(root, 'LCS')
    if not game:
        raise ValueError('LCS image required for transit')
    rows = []
    for route, stations in zip(fields(game, u32(game, 204) + 112, 'II'), (3, 4)):
        length, duration, count, points, lines = fields(game, route, 'ffh2xII')
        intervals = 4 * stations + 1
        if not (1 < count < 4096 and length > 0 and duration > 0 and
                fields(game, lines + intervals * 20 + 4, 'f')[0] == duration):
            raise ValueError('Invalid train timetable')
        rows.append((length, duration, count, intervals))
        rows.extend(fields(game, points + i * 16, '4f') for i in range(count))
        rows.extend(fields(game, lines + i * 20 + 4, '4f') for i in range(intervals))
    model = u32(game, u32(game, 60) + 192 * 4)
    rows.extend(fields(game, model + 0x50 + i * 16, '3f') for i in range(3, 8))
    out = stage / TRANSIT
    out.parent.mkdir(exist_ok=True, parents=True)
    out.write_text('\n'.join(' '.join(map(str, row)) for row in rows) + '\n', 'ascii')


def generate(root, title, stage):
    vcs = title == 'VCS'
    if not vcs:
        check_legacy_lcs(root)
    folder = 'GTAVCS' if vcs else 'GTALCS'
    prefix = 'UPDATE\\' + root.name.upper() + '\\'
    old = 'UPDATE\\' + folder + '\\'
    source = root / ('data/story.dat' if vcs else 'data/gta_lcs.dat')
    if vcs and not source.exists():
        source = root / 'data/gta_vcs.dat'
    base = 'city' if vcs else 'lcworld'
    archive = root / f'models/{base}.img'
    default = (root / 'data/default.dat').read_text('ascii').replace(old, prefix)
    world = source.read_text('ascii').replace(old, prefix)
    ide = (root / f'data/maps/{base}.ide').read_text('ascii')
    aliases, bindings = bind(root, title, ide, default + '\n' + world, archive)
    print(f'{title} bindings={len(bindings.splitlines())} original names={len(aliases)}')
    maps = stage / 'data/maps'
    maps.mkdir(parents=True)
    (stage / 'models').mkdir()
    transform = None
    if not vcs:
        from tools.Installer import lcs_lights
        lights = lcs_lights.attachments(root)

        def transform(name, data):
            return lcs_lights.attach(data, lights.pop(name)) if name in lights else data

    rewrite_img(archive, stage / 'models/world.img', aliases, transform=transform)
    (maps / 'models.tsv').write_text(bindings, 'ascii')
    (maps / 'world.ide').write_text(rename_text(ide, aliases), 'ascii')
    handling.convert(root, title, stage / 'data/handling.cfg')
    roles = {**COMMON, **(VCS if vcs else LCS)}
    if not vcs:
        lcs_transit(root, stage)
        roles['TRANSIT'] = TRANSIT
        if (root / 'data/maps/samplers.tsv').is_file():
            roles['LCS_SAMPLERS'] = 'data/maps/samplers.tsv'
    if old != prefix:
        roles['DEFAULT'] = 'data/stock.dat'
        (stage / 'data/stock.dat').write_text(default, 'ascii')
    (stage/radio.CATALOG).parent.mkdir(parents=True, exist_ok=True)
    (stage/radio.CATALOG).write_text(radio.catalog(root/'audio', title), 'ascii')
    roles['RADIO'] = radio.CATALOG
    lines = [f'#STORIES GAME {title}']
    for role, path in roles.items():
        if not (stage / path).exists() and not (root / path).exists():
            raise ValueError(f'Missing resource {path}')
        lines.append(f'#STORIES {role} ' + prefix + path.upper().replace('/', '\\'))
    ipls = 0
    for line in world.splitlines():
        if line == 'IMG ' + prefix + r'MODELS\GTA3.IMG':
            lines.append('#STORIES BIND MODELS')
        elif line == 'IMG ' + prefix + 'MODELS\\' + base.upper() + '.IMG':
            line = 'IMG ' + prefix + r'MODELS\WORLD.IMG'
        elif line == 'IDE ' + prefix + 'DATA\\MAPS\\' + base.upper() + '.IDE':
            line = 'IDE ' + prefix + r'DATA\MAPS\WORLD.IDE'
        elif line.startswith('IPL ' + prefix) and line.endswith('.IPL'):
            data = (root.parents[1] / line[4:]).read_text('ascii')
            path = f'data/maps/w{ipls}.ipl'
            (stage / path).write_text(rename_text(data, aliases), 'ascii')
            line = 'IPL ' + prefix + path.upper().replace('/', '\\')
            ipls += 1
        if line.startswith('IMG ') and len(line[4:]) > 38:
            raise ValueError(f'IMG path exceeds the SA streaming limit: {line}')
        lines.append(line)
    if not ipls or '#STORIES BIND MODELS' not in lines:
        raise ValueError(f'Incomplete legacy list {source}')
    lines = model_slots.plan(root, title, lines, stage)
    if vcs:
        lines = vehicle_slots.plan(root, lines, stage)
    else:
        from tools.Installer import lcs_slots
        lines = lcs_slots.plan(root, lines, stage, default, transform)
        if lights:
            raise ValueError(f'Unbound LCS light models {sorted(lights)}')
    from tools.Installer import stock_slots
    lines = stock_slots.plan(root, lines, stage)
    if not vcs:
        lcs_slots.garage_files(root, stage, lines)
    private = stage / '.install'
    private.mkdir()
    (private / 'stock.dat').write_text('\n'.join(lines) + '\n', 'ascii')
    (stage / 'data/handling.cfg').rename(private / 'handling.cfg')
    outputs = sorted(p for group in (private, stage/'data', stage/'models', stage/'audio') for p in group.rglob('*') if p.is_file())
    receipt = private / 'package.sha256'
    revision = 1 if vcs else 8
    receipt.write_text(f'STORIES {revision} {title}\n' + ''.join(
        f'{digest(path)} {path.stat().st_size} {path.relative_to(stage).as_posix()}\n' for path in outputs), 'ascii')


def upgrade_elements(root):
    """Refresh only pristine public files. Preserve private receipts and overrides."""
    from tempfile import TemporaryDirectory
    root = root.resolve(strict=True)
    stock = (root / '.install/stock.dat').read_bytes()
    if stock.startswith(b'#STORIES GAME LCS'):
        live = root / 'data/gta.dat'
        if b'#STORIES WEAPONS ' in live.read_bytes():
            return
        if not (root / LCS['WEAPONS']).is_file():
            raise ValueError('LCS weapon definitions missing')
        split = stock.index(b'\n') + 1
        ending = b'\r\n' if stock[:split].endswith(b'\r\n') else b'\n'
        role = 'UPDATE\\' + root.name.upper() + '\\' + LCS['WEAPONS'].upper().replace('/', '\\')
        updated = stock[:split] + b'#STORIES WEAPONS ' + role.encode('ascii') + ending + stock[split:]
    elif stock.startswith(b'#STORIES GAME VCS'):
        live = root / 'data/handling.cfg'
        stock = (root / '.install/handling.cfg').read_bytes()
        with TemporaryDirectory(dir=root) as folder:
            cfg = Path(folder) / live.name
            handling.convert(root, 'VCS', cfg)
            updated = cfg.read_bytes()
    else:
        raise ValueError('Not a Stories package')
    if live.read_bytes() == updated:
        return
    # A previous generated watercraft package can lack only the lean row.
    previous = b''.join(row for row in updated.splitlines(True) if not row.startswith(b';JETSKI '))
    generated = {stock, previous}
    if live.name == 'handling.cfg':
        with TemporaryDirectory(dir=root) as folder:
            cfg = Path(folder) / live.name
            handling.convert(root, 'VCS', cfg, legacy_boats=True)
            legacy = cfg.read_bytes()
            generated.add(legacy)
            generated.add(b''.join(row for row in legacy.splitlines(True) if not row.startswith(b';JETSKI ')))
    if live.read_bytes() not in generated:
        raise ValueError(f'Custom file preserved. Merge the new definitions manually in {live}')
    with TemporaryDirectory(dir=root) as folder:
        pending = Path(folder) / live.name
        pending.write_bytes(updated)
        pending.replace(live)
    print(f'Updated {live}')


if __name__ == '__main__':
    import argparse
    parser = argparse.ArgumentParser(description='Update pristine Stories element definitions')
    parser.add_argument('--upgrade-elements', nargs='+', type=Path, required=True)
    for package in parser.parse_args().upgrade_elements:
        upgrade_elements(package)
