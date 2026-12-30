"""Allocate LCS source models separately from SA and build compatible vehicle clumps."""
import csv
from pathlib import Path
import struct
import sys
from types import SimpleNamespace

from tools.Assets.disc import check, u32
from tools.Installer.lcs_disc import fields, name
from tools.Installer.model_names import directory, game_data

# SA supplies the vehicle subclass, animation group and host audio event routing.
# Distinct LCS models may share these defaults but never a live streaming slot.
CHASSIS = {
    'SPIDER': 480, 'IDAHO': 549, 'STINGER': 555, 'INFERNS': 411, 'BLISTA': 418,
    'KURUMA': 516, 'HEARSE': 442, 'BELLYUP': 498, 'MRWONGS': 498, 'MAFIACR': 405,
    'YAKUZCR': 506, 'BORGNIN': 438, 'TOYZ': 459, 'CAMPVAN': 482, 'SHELBY': 475,
    'PONTIAC': 603, 'ESPRIT': 506, 'HOTROD': 434, 'FORELLI': 405, 'ANGEL': 463,
    'NOODLBO': 448, 'SANCH2': 468, 'FBICAR': 490, 'TRAIN': 538, 'BARRACK': 433,
    'POLICAR': 596, 'YARDICR': 412, 'DIABLCR': 475, 'COLOMCR': 470, 'HOODSCR': 482,
    'PANLANT': 482, 'BALLOT': 482, 'SINDACO': 405, 'ANGEL2': 463, 'GHOST': 430,
    'VCNMAV': 488, 'AEROPL': 577, 'HELI': 487, 'DODO': 593, 'FERRY': 484,
}


# CModelIndices door family, keyed by original names before SA slot translation.
# The crusher lid has its own motion and is not a sliding or rotating door.
GARAGE_MODELS = frozenset("""
    oddjgaragdoor bombdoor door_bombshop vheistlocdoor door2_garage ind_slidedoor bankjobdoor
    door_jmsgrage ind_safeh_gdoor door_sfehousegrge shedgaragedoor door4_garage
    door_col_compnd_01 door_col_compnd_02 door_col_compnd_03 door_col_compnd_04 door_col_compnd_05
    impex_door salvgarage door3_garage leveldoor2 double_garage_dr amcogaragedoor towergaragedoor1
    towergaragedoor2 towergaragedoor3 plysve_gragedoor impexpsubgrgdoor sub_sprayshopdoor
    ind_plyrwoor 8ballsuburbandoor door_nthgrage hangardoor1 hangardoor2 neds_door fs_wrhsedoor
    jm_contragarage jm_imp_salvgarage door2_sjl
""".split())


def garage_files(root, stage, lines):
    from tools.Assets.ide import GARAGE_DOOR
    from tools.Installer.lcs_runtime import object_profile
    host = root.parents[1]
    prefix = str(root.relative_to(host)).upper() + '\\'

    def read(path):
        relative = (host / path).relative_to(root)
        staged = stage / relative
        return (staged if staged.is_file() else root / relative).read_text('ascii').splitlines()

    ide, = [s for s in lines if s.startswith('IDE ' + prefix) and s.endswith('\\WORLD.IDE')]
    obj, = [s for s in lines if s.startswith('#STORIES OBJECT ')]
    names, = [s for s in lines if s.startswith('#STORIES MODEL_BINDINGS ')]
    profiles = read(obj.split()[-1])
    check(profiles.pop() == '*', 'Missing LCS object terminator')
    data = game_data(root, 'LCS')
    table = u32(data, 60)
    placed = {a[1].strip() for line in lines if line.startswith('IPL ' + prefix)
              for row in read(line[4:]) if len(a := row.split(',')) >= 11}
    doors = {}
    for row in read(names.split()[-1]):
        a = row.split()
        if a[0] != 'object' or a[4] not in placed or a[-1].lower() not in GARAGE_MODELS:
            continue
        ptr = u32(data, table + 4 * int(a[1]))
        check(ptr and u32(data, ptr + 8) == int(a[5], 16), 'Garage model identity mismatch')
        doors[a[4]] = ptr
    world = read(ide[4:])
    for i, line in enumerate(world):
        a = [x.strip() for x in line.split(',')]
        if len(a) < 5 or a[1] not in doors:
            continue
        profile = object_profile(data, doors.pop(a[1]), int(a[4]), garage=True)
        check(profile, 'Missing garage object profile ' + a[1])
        profiles.append(a[1] + ' ' + profile)
        a[4] = str(int(a[4]) | GARAGE_DOOR)
        world[i] = ', '.join(a)
    check(not doors and len(profiles) > len(read(obj.split()[-1])), 'Missing garage definitions')
    folder = stage / 'data/slots'
    folder.mkdir(parents=True, exist_ok=True)
    (folder / 'object.dat').write_text('\n'.join([*profiles, '*', '']), 'ascii')
    (folder / 'doors.ide').write_text('\n'.join([*world, '']), 'ascii')
    lines[lines.index(ide)] = 'IDE ' + prefix + r'DATA\SLOTS\DOORS.IDE'
    lines[lines.index(obj)] = '#STORIES OBJECT ' + prefix + r'DATA\SLOTS\OBJECT.DAT'


def shared_textures(data):
    from leeds import raster
    from renderware import txd_texture
    table, _, count = fields(data, u32(data, 96), '3I')
    index, = [i for i in range(count) if data[table+i*28+8:table+i*28+16] == b'generic\0']
    head = u32(data, table+index*28)+8
    link = u32(data, head)
    result = {}
    while link != head:
        check(8 <= link <= len(data)-40 and u32(data, link-4) == head-8, 'Invalid LCS shared texture')
        key = name(data[link+8:link+40]).lower()
        check(key not in result and len(result) < 128, 'Repeated LCS shared texture')
        result[key] = txd_texture(key, raster(data, u32(data, link-8)-8, 0))
        link = u32(data, link)
    return result


def component_collision(body, key):
    """Fit one box to each solid component in clump space for a render-only aircraft."""
    from renderware import mesh_bounds
    from tools.Assets.vehicle_rw import Rig, wheel_layout
    rig = Rig(body)
    points = []
    boxes = bytearray()
    for index, mesh, _ in rig.parts:
        if rig.names[index] not in ('chassis_hi', 'tail', 'skid_left', 'skid_right', 'topknot'):
            continue
        geometry = rig.geometry[mesh]
        start, count = wheel_layout(geometry)
        vertices = list(struct.iter_unpack('<3f', geometry[start+24:start+24+count*12]))
        while index:
            pose = fields(rig.records[index], 0, '12f')
            parent, = fields(rig.records[index], 48, 'i')
            check(0 <= parent < index, 'Invalid LCS component parent')
            vertices = [tuple(x*pose[j] + y*pose[j+3] + z*pose[j+6] + pose[9+j] for j in range(3))
                        for x, y, z in vertices]
            index = parent
        low, high, _ = mesh_bounds(vertices)
        boxes.extend(struct.pack('<6f4B', *low, *high, 63, 0, 0, 0))
        points.extend(vertices)
    check(points and boxes, 'No solid components for ' + key)
    low, high, sphere = mesh_bounds(points)
    header = struct.pack('<4sI22sH10f3HBB10I', b'COL3', 112+len(boxes), key.encode(), 0,
                         *low, *high, *sphere, 0, len(boxes)//28, 0, 0, 0, 2, 0, 116, 0, 0, 0, 0, 0, 0, 0)
    return header + boxes


def collision(stage, model, body):
    """Attach the ASI's COL3 record to the decoded vehicle clump."""
    from vcs_model_assets import rw_chunk
    key = 'lsv' + str(model)
    col = (component_collision(body, key) if model == 198 else
           (stage / 'vehicle-cols' / (key + '.col')).read_bytes())
    return rw_chunk(3, rw_chunk(0x253F2FA, col))


def articulate_ferry(rig):
    """Restore moving doors from the two end panels in the PS2 hull atomic."""
    from tools.Assets.vehicle_rw import wheel_layout
    from vcs_model_assets import chunks, rw_chunk

    hull, geo, atom = next(part for part in rig.parts if rig.names[part[0]] == 'boat')
    data = rig.geometry[geo]
    sphere, count = wheel_layout(data)
    flags, triangles = struct.unpack_from('<II', data, 24)
    check(flags == 0x10037, 'Unexpected LCS ferry vertex layout')
    faces = list(struct.iter_unpack('<4H', data[sphere - 8*triangles:sphere]))
    materials = next(data[start-12:end] for kind, start, end in chunks(data, 12, len(data)) if kind == 8)
    offset = fields(rig.records[hull], 36, '3f')
    vertices = [tuple(x + d for x, d in zip(fields(data, sphere + 24 + i*12, '3f'), offset))
                for i in range(count)]

    # The PS2 hull has only the two threshold strips. Extend their material
    # across the drive-through bay, matching the walkable surface at z=2.8.
    deck = len(vertices)
    deck_uv = []
    for y in (-17.27, 17.27):
        for x in (-5.32, 5.32):
            vertices.append((x, y, 2.8))
            deck_uv.append((1.51 - x*.282, .15 + y*.234))

    def geometry(parts, origin):
        ids = sorted({i for a, b, _, c in parts for i in (a, b, c)})
        remap = {old: new for new, old in enumerate(ids)}
        raw = bytearray(struct.pack('<4I', flags & ~1, len(parts), len(ids), 1))
        # The ferry has one UV set and no prelight array (rpGEOMETRYPRELIT).
        for i in ids:
            raw.extend(data[40 + 8*i:40 + 8*(i+1)] if i < deck else struct.pack('<2f', *deck_uv[i-deck]))
        batches = {}
        for a, b, material, c in parts:
            raw.extend(struct.pack('<4H', remap[a], remap[b], material, remap[c]))
            batches.setdefault(material, []).extend((remap[b], remap[a], remap[c]))
        coords = [tuple(x - y for x, y in zip(vertices[i], origin)) for i in ids]
        radius = max(sum(x*x for x in point) for point in coords)**.5
        raw.extend(struct.pack('<4fII', 0, 0, 0, radius, 1, 1))
        for point in coords:
            raw.extend(struct.pack('<3f', *point))
        normals = sphere + 24 + count*12
        for i in ids:
            raw.extend(data[normals + 12*i:normals + 12*(i+1)] if i < deck else struct.pack('<3f', 0, 0, 1))
        mesh = bytearray(struct.pack('<III', 0, len(batches), len(parts)*3))
        for material, batch in sorted(batches.items()):
            mesh.extend(struct.pack(f'<II{len(batch)}I', len(batch), material, *batch))
        result = rw_chunk(15, rw_chunk(1, bytes(raw)) + materials + rw_chunk(3, rw_chunk(1294, bytes(mesh))))
        start, size = wheel_layout(result)
        check(start + 24 + 24*size == len(raw) + 24, 'Invalid articulated ferry geometry')
        return result

    for sign, side in ((1, 'front'), (-1, 'back')):
        frame = rig.names.index(f'door_{side}_dummy')
        # Both panels occupy a narrow slab directly below their hinge.
        origin = (0, sign*17.27, 6.6)
        selected = [face for face in faces if all(16.35 < sign*vertices[i][1] < 17.6 and
                    2.6 < vertices[i][2] < 6.8 for i in (face[0], face[1], face[3]))]
        check(20 <= len(selected) <= 64, 'Unrecognized ferry door geometry')
        faces = [face for face in faces if face not in selected]
        rig.records[frame] = bytearray(struct.pack('<12fii', 1,0,0, 0,1,0, 0,0,1, *origin, 0, 0))
        member = bytearray(atom)
        struct.pack_into('<II', member, 24, frame, len(rig.geometry))
        rig.parts.append((frame, len(rig.geometry), bytes(member)))
        rig.geometry.append(geometry(selected, origin))
    faces.extend([(deck+1, deck, 2, deck+2), (deck+3, deck+1, 2, deck+2)])
    rig.geometry[geo] = geometry(faces, offset)


def special_rig(rig, game, model, kind):
    from tools.Assets.vehicle_rw import bind_plane_wheels, restore_car_dummies
    from vcs_model_assets import rw_chunk

    def rename(i, name):
        rig.names[i] = name
        rig.extensions[i] = rw_chunk(3, rw_chunk(0x253F2FE, name.encode('ascii')))

    def frame(name, pos, parent=0):
        i = len(rig.records)
        rig.records.append(bytearray(struct.pack('<12fii', 1,0,0, 0,1,0, 0,0,1, *pos, parent, 0)))
        rig.names.append('')
        rig.extensions.append(b'')
        rename(i, name)
        return i

    def child(index, name, *, duplicate=False):
        f, g, atom = rig.parts[index]
        new = frame(name, (0, 0, 0), f)
        updated = bytearray(atom)
        struct.pack_into('<I', updated, 24, new)
        if duplicate:
            rig.parts.append((new, g, bytes(updated)))
        else:
            rig.parts[index] = (new, g, bytes(updated))

    restore_car_dummies(rig, game, model, lcs=True)
    if kind == 'heli':
        # Leeds car-based helicopters use bonnet and windscreen for the
        # stationary and blurred top rotor, boot and rear bumper for the tail.
        rotors = {'bonnet_dummy': 'static_rotor', 'windscreen_dummy': 'moving_rotor',
                  'boot_dummy': 'static_rotor2', 'bump_rear_dummy': 'moving_rotor2'}
        for j, (f, g, atom) in enumerate(list(rig.parts)):
            name = rig.names[f]
            if name in rotors:
                rename(f, rotors[name])
            elif name.startswith('door_') and name.endswith('_dummy'):
                child(j, name[:-6] + '_ok')
            elif name in ('toprotor', 'backrotor'):
                suffix = '2' if name == 'backrotor' else ''
                rename(f, 'rotor_pivot' + suffix)
                child(j, 'moving_rotor' + suffix, duplicate=True)
                child(j, 'static_rotor' + suffix)
            elif name == 'chassis_dummy':
                child(j, 'chassis_hi')
        if 'wheel_rf_dummy' not in rig.names:
            for side, skid in [('l', 'skid_left'), ('r', 'skid_right')]:
                i = rig.names.index(skid)
                x, y, z = fields(rig.records[i], 36, '3f')
                geo, = [rig.geometry[g] for f, g, _ in rig.parts if f == i]
                from tools.Assets.vehicle_rw import wheel_layout
                offset, n = wheel_layout(geo)
                vertices = list(struct.iter_unpack('<3f', geo[offset+24:offset+24+n*12]))
                for end, edge in [('f', max), ('b', min)]:
                    frame('wheel_' + side + end + '_dummy', (x, y+edge(p[1] for p in vertices), z))
        check({'static_rotor', 'moving_rotor', 'wheel_rf_dummy'} <= set(rig.names), 'Missing helicopter nodes')
    elif kind == 'plane':
        return bind_plane_wheels(rig.serialize())
    elif kind == 'train':
        for side, label in [('l', 'lhs'), ('r', 'rhs')]:
            rename(rig.names.index('door_' + label + '_dummy'), 'door_' + side + 'f_dummy')
    elif kind == 'boat':
        rename(rig.names.index('chassis_hi'), 'boat')
        rename(rig.names.index('chassis_vlo'), 'boat_vlo')
        if model == 192:
            articulate_ferry(rig)
    return rig.serialize()


def vehicles(root, stage, transform):
    from renderware import img, txd
    from vcs_model_assets import native_textures, vehicle_material_textures
    from tools.Assets.vehicle_rw import Rig, resident_wheel, scaled_wheel, wheel_rig, restore_car_dummies
    from tools.Installer.models import archive_members

    host = root.parents[1]
    data = game_data(root, 'LCS')
    check(data, 'LCS disc required for vehicle wheels and attachments')
    pointers = fields(data, u32(data, 60), f'{u32(data, 56)}I')
    game = SimpleNamespace(data=bytearray(data), model=pointers.__getitem__)
    decoder = Path(getattr(sys, '_MEIPASS', Path(__file__).resolve().parents[2]/'build'))/'StoriesModelLCS.exe'
    shared = shared_textures(data)
    definitions, chassis = {}, {}
    for line in (host/'data/vehicles.ide').read_text('latin1').splitlines():
        row = line.partition('#')[0].replace(',', ' ').split()
        if len(row) >= 11 and row[0].isdigit():
            definitions[int(row[0])] = row
            chassis.setdefault(row[5], int(row[0]))
    chassis.update(CHASSIS)
    members = archive_members(root/'models/gta3.img', trim=True)
    for key, raw in members.items():
        members[key] = transform(key, raw)
    wheels, extra, bindings = {}, [], []
    with (host/'models/gta3.img').open('rb') as stream, (root/'data/vehicles.tsv').open() as source:
        entries = {key: (sector, size) for sector, size, _, key in directory(stream)}
        for record in csv.DictReader(source, delimiter='\t'):
            model, key, kind = int(record['id']), record['key'], int(record['type'])
            donor = chassis[key]
            row = definitions[donor].copy()
            if kind == 0 and key == 'DODO':
                donor = 400
                row = definitions[donor].copy()
            sector, size = entries[row[1].lower()+'.dff']
            stream.seek(sector*2048)
            raw = stream.read(size*2048)
            base = raw[:12+u32(raw, 4)]
            check(b'COL' in base, f'Missing collision for {key}')
            original = members[f'lcm{model}.dff']
            texture = fields(data, pointers[model]+30, 'h')[0]
            textures = native_textures(members[f'lct{texture}.txd'])
            if kind == 0 and row[3] == 'car':
                wheel, scale = int(record['wheelID']), float(record['wheelScale'])
                if wheel not in wheels:
                    wheels[wheel] = resident_wheel(game, wheel, decoder, stage, lcs=True)
                mesh, images = wheels[wheel]
                tire = scaled_wheel(mesh, scale)
                body = wheel_rig(original, base, tire, game, model, lcs=True)
                check(body, f'Incompatible LCS wheel hierarchy {model} {key}')
                textures.update(images)
            elif kind in (1, 5):
                rig = Rig(original)
                if kind == 5:
                    restore_car_dummies(rig, game, model, lcs=True)
                body = rig.serialize()
            else:
                body = special_rig(Rig(original), game, model, row[3])
            rig = Rig(body)
            rig.extension = collision(stage, model, body)
            body = rig.serialize()
            for missing in sorted(vehicle_material_textures(body)-textures.keys()):
                textures[missing] = shared[missing]
            slot = 27000 + model
            stem = f'lsv{model}'
            row[:3] = [str(slot), stem, stem]
            row[5] = key
            extra.append(', '.join(row))
            bindings.append(f'{model} {slot} {donor}')
            members[stem+'.dff'] = body
            members[stem+'.txd'] = txd(list(textures.values()))
    check(len(bindings) == 87, 'Incomplete LCS vehicle roster')
    print('Independent LCS vehicles:', len(bindings))
    folder = stage/'data/slots'
    folder.mkdir(parents=True, exist_ok=True)
    (folder/'vehicles.ide').write_text('\n'.join(['cars', *extra, 'end', '']), 'ascii')
    (folder/'models.tsv').write_text('\n'.join(bindings)+'\n', 'ascii')
    (stage/'models/slots').mkdir(parents=True, exist_ok=True)
    img(stage/'models/slots/gta3.img', list(members.items()))


def plan(root, lines, stage, defaults, transform):
    vehicles(root, stage, transform)
    folder = stage/'data/slots'
    prefix = str(root.relative_to(root.parents[1])).upper() + '\\'
    # Keep stock peds registered. The same slot translation applies to outfit
    # requests, named cast requests and numeric script ped models.
    slots = {}
    for filename in ('outfits.tsv', 'pedmodels.tsv'):
        rows = []
        for row in (root/'data'/filename).read_text('ascii').splitlines():
            key, value = row.rsplit(maxsplit=1)
            old = int(value)
            check(old not in slots and 9 <= old < 265, 'Duplicate LCS ped')
            slots[old] = 28000 + old
            rows.append(f'{key} {slots[old]}')
        (folder/filename).write_text('\n'.join(rows)+'\n', 'ascii')
    peds = []
    for row in (root/'data/peds.ide').read_text('latin1').splitlines():
        old, _, rest = row.partition(',')
        if old.strip().isdigit() and int(old) in slots:
            check(rest.strip().startswith('lcp'), 'Expected LCS pedestrian')
            peds.append(f'{slots.pop(int(old))},{rest}')
    check(len(peds) == 166 and not slots, 'Incomplete LCS ped roster')
    (folder/'peds.ide').write_text('\n'.join(['peds', *peds, 'end', '']), 'ascii')
    old = 'IDE ' + prefix + r'DATA\PEDS.IDE'
    check(defaults.count(old) == 1, 'Missing LCS peds list')
    new = ['IDE DATA\\PEDS.IDE', 'IDE '+prefix+r'DATA\SLOTS\PEDS.IDE',
           'IDE '+prefix+r'DATA\SLOTS\VEHICLES.IDE']
    (folder/'default.dat').write_text(defaults.replace(old, '\n'.join(new)), 'ascii')
    lines = [*lines[:1], '#STORIES LCS_VEHICLES ' + prefix + r'DATA\SLOTS\MODELS.TSV', *lines[1:]]
    for i, line in enumerate(lines):
        if line.startswith(('#STORIES DEFAULT ', '#STORIES OUTFITS ', '#STORIES PED_MODELS ')):
            lines[i] = line.rsplit(' ', 1)[0] + ' ' + prefix + 'DATA\\SLOTS\\' + (
                'DEFAULT.DAT' if line.startswith('#STORIES DEFAULT ') else Path(line.split()[-1]).name)
        elif line == 'IMG '+prefix+r'MODELS\GTA3.IMG':
            lines[i] = 'IMG '+prefix+r'MODELS\SLOTS\GTA3.IMG'
            check(len(lines[i][4:]) <= 38, 'LCS vehicle archive path too long')
    return lines
