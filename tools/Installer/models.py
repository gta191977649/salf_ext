"""Bind the native DFF/TXD inventory to the installed SA engine's IDE slots."""
import csv
import re
import struct
import shutil

from ps2 import GameData, u32
import renderware
from vcs_model_assets import adapt_pedestrian
from tools.Assets import cast, roster, ped_skeleton
from tools.Assets.disc import check
from tools.Assets.vehicle_rw import bind_hovercraft, bind_plane_wheels, bind_quad
from tools.Assets.player_assets import load_disc, verify_ped
from tools.Build.sandbox import OFFICE_MODELS
from tools.Installer.special_ped import bind_special

# The slot supplies the SA engine class and handling identifier only. Geometry,
# textures, attachment points and collision come from the disc converter.
VEHICLE_SLOTS = {
    **roster.EXTRA, 181: 486, 191: 523, 198: 539, 221: (578, 433), 222: 512,
    225: 595, 234: 427, 235: 498, 244: 423, 263: 447, 268: 490, 276: 421,
    279: 417, 280: 577,
}
ADDED_PED_SLOTS = {15: 181, 143: 182}
PED_SLOTS = {0: 9, 11: 14, 135: 15, 151: 16}
CLASSES = ('normal', 'poorfamily', 'richfamily', 'executive', 'worker', 'big', 'taxi',
           'moped', 'motorbike', 'leisureboat', 'workerboat', 'leisureboat', 'leisureboat')


def archive_members(path, trim=False):
    raw = path.read_bytes()
    count = u32(raw, 4)
    check(raw[:4] == b'VER2' and 0 < count <= 65535 and len(raw) % 2048 == 0, 'Invalid IMG')
    entries = {}
    for start, size, flags, name in struct.iter_unpack('<IHH24s', raw[8:8 + count * 32]):
        key = name.rstrip(b'\0').decode('ascii')
        check(key not in entries and not flags and size and start * 2048 >= 8 + count * 32 and
              (start + size) * 2048 <= len(raw), 'Invalid IMG extent ' + key)
        entry = raw[start * 2048:(start + size) * 2048]
        if trim:
            end = u32(entry, 4) + 12
            check(12 < end <= len(entry) and not any(entry[end:]), 'Bad RW length ' + key)
            entry = entry[:end]
        entries[key] = entry
    return entries


def ped_row(slot, name, style='man', block='man'):
    return (f'{slot}, {name}, {name}, CIVMALE, STAT_SENSIBLE_GUY, {style}, 0, 0, {block}, '
            '1,4, PED_TYPE_GEN, VOICE_GEN_MALE01, VOICE_GEN_MALE01')


def convert_models(ctx):
    disc = load_disc(ctx.image, False)
    game = GameData(disc)
    raw = game.data
    palette = u32(raw, 0x90)
    target = ped_skeleton.neutral((ctx.host / 'anim/ped.ifp').read_bytes())
    with ctx.report.open(encoding='ascii', newline='') as report:
        models = [row for row in csv.DictReader(report, delimiter='\t') if row['status'] == 'converted']
    files = archive_members(ctx.raw, trim=True)
    check(len(models) * 2 == len(files) == 620, 'Unexpected PS2 roster')
    output = ctx.out / 'data'
    styles, blocks = roster.movement_names(raw), roster.movement_files(raw)
    bindings, omitted, used = [], set(), set()
    aliases = {}
    player = None
    peds = []
    for filename, kind, code in [('peds.ide', 'ped', '7'), ('vehicles.ide', 'vehicle', '6'),
                                 ('default.ide', 'weapon', '4')]:
        text = (ctx.host / 'data' / filename).read_text('latin1')
        pattern = re.compile(r'(?m)^(\d+),[^\r\n]+')
        rows = {int(m[1]): re.split(r'[,\s]+', m[0].strip()) for m in pattern.finditer(text)}
        lookup = {fields[1].lower(): slot for slot, fields in rows.items()}
        available = iter(i for i in sorted(rows) if 20 <= i < 260)
        changes = {}
        for record in models:
            if record['type'] != code:
                continue
            i, name = int(record['id']), record['model']
            offset = game.model(i)
            check(raw[offset + 16] == int(code) and u32(raw, offset + 8) == int(record['key']), 'Model mismatch')
            mesh = name + '.dff'
            texture = f'vcs{i}'
            check(mesh in files and texture + '.txd' in files, 'Unpaired model ' + name)
            if kind == 'ped':
                # Keep the previously published SA slots stable across upgrades.
                slot = ADDED_PED_SLOTS.get(i, PED_SLOTS.get(i))
                if slot is None:
                    slot = next(available)
                group = u32(raw, offset + 48)
                changes[slot] = (ped_row(slot, name) if i in PED_SLOTS else
                                 ped_row(slot, name, styles[group], blocks[group]))
                if record['stream'] == 'special01':
                    check(i == 15 and record['texture'] == '13', 'Unexpected named character')
                    files[mesh] = bind_special(files[mesh])
                else:
                    body = adapt_pedestrian(files[mesh], 'plr' if i == 0 else f'p{i}',
                                            raw[offset:offset + 252], raw[palette:palette + 720])
                    files[mesh] = ped_skeleton.retarget_model(body, target)
                peds.append(i)
                if i == 0:
                    verify_ped(files[mesh], files[texture + '.txd'])
                    player = files[mesh]
            else:
                binding = roster.WEAPONS[i] if kind == 'weapon' else VEHICLE_SLOTS.get(i, lookup.get(name))
                check(binding is not None, 'No SA slot for ' + name)
                slot, parent = binding if isinstance(binding, tuple) else (binding, binding)
                entry = rows[parent].copy()
                # SA looks up the IDE name in carcols, carmods and weapon.dat
                # before the VCS runtime can bind the original PS2 IDs.
                stream = rows[slot][1].lower()
                aliases[mesh] = stream + '.dff'
                entry[:3] = str(slot), stream, texture
                if kind == 'vehicle':
                    entry[5] = raw[offset + 344:offset + 352].split(b'\0')[0].decode('ascii')
                    group = raw[offset + 0x275]
                    entry[7] = CLASSES[group] if group < len(CLASSES) else 'ignore'
                    entry[8] = str(raw[offset + 0x272])
                    if slot == 539:
                        check(entry[3] == 'plane', 'Hovercraft requires the Vortex chassis')
                        files[mesh] = bind_hovercraft(files[mesh])
                    if entry[3] == 'plane':
                        files[mesh] = bind_plane_wheels(files[mesh])
                    if u32(raw, offset + 84) == 9:
                        check(entry[3] == 'quad', 'Quad is bound to a different SA chassis')
                        files[mesh] = bind_quad(files[mesh])
                    if entry[3] in ('car', 'bike', 'quad'):
                        entry[12:14] = [format(f, '.7g') for f in struct.unpack_from('<ff', raw, offset + 88)]
                changes[slot] = ','.join(entry)
            check(slot in rows and slot not in used, f'Duplicate or unknown SA slot {slot} for {name}')
            used.add(slot)
            bindings.append((i, slot, kind))
            omitted.add(aliases.get(mesh, mesh).lower().encode())
        if kind == 'ped':
            changes.update({s: ped_row(s, f'office{s}') for s in OFFICE_MODELS if s < 100})
        result = pattern.sub(lambda m: changes.get(int(m[1]), m[0]), text)
        (output / filename).write_text(result, 'latin1')
    (output / 'models.tsv').write_text(''.join(f'{i} {s} {k}\n' for i, s, k in sorted(bindings)), 'ascii')
    image = ctx.out / 'models/gta3.img'
    members = [(aliases.get(key, key), data) for key, data in files.items()]
    check(len(set(name.lower() for name, _ in members)) == len(files), 'Ambiguous SA stream aliases')
    renderware.img(image, members)
    icon_data = roster.bind_weapon_icons(image.read_bytes(), (output / 'default.ide').read_text('latin1'))
    image.write_bytes(icon_data)
    image.with_suffix('.dir').write_bytes(icon_data[8:8 + len(files) * 32])
    moves = roster.locomotion(game, disc, peds, source=ctx.host, output=ctx.base)
    shutil.copyfile(ctx.base / 'ped.ifp', ctx.out / 'anim/ped.ifp')
    cast.gestures(disc, raw, ctx.base, ctx.host)
    print('Bound', len(bindings), 'models and', len(moves), 'movement clips', flush=True)
    return player, omitted
