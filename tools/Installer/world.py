"""Convert SLUS-21590 entity pools, streamed geometry, object profiles and placements."""
import json
import math
from pathlib import Path
import re
import shutil
import struct
import subprocess
from types import SimpleNamespace

import convert
from modelnames import model_hash
from ps2 import GameData, MALL_SCOPE
from tools.Assets import city, player_world, script_assets, world_index
from tools.Assets.disc import Disc, check, u32
from tools.Installer.entrances import shops
from tools.Installer.model_names import lookup
from tools.Assets.player_assets import load_disc, spawn_record
from tools.Build.mission_pack import apply_surface_light


class DiscNames:
    """Use the shared Stories dictionary as a fallback for missing g3DTZ names."""

    def __init__(self, text, data):
        self.names = lookup()
        self.data = data
        for key, name in re.findall(r'\{\s*(0x[0-9a-fA-F]+),\s*"([^"]+)"', text):
            if model_hash(name) == int(key, 16):
                self.names[int(key, 16)] = name

    def model(self, model):
        offset = u32(self.data, u32(self.data, 60) + 4 * model)
        return self.names.get(u32(self.data, offset + 8)), 'g3DTZ'


def check_pools(game):
    # g3DTZ ResourceImage.cpp, Pools.h, Entities.h and extractIPLs.cpp.
    # CPool flags use the high bit to mark free slots. Each PS2 CEntity is 96 bytes.
    data = game.data
    check(game.model_count == 7941, 'Unexpected model directory')
    count = 0
    for pool in struct.unpack_from('<III', data, 36):
        items, flags, slots = struct.unpack_from('<III', data, pool)
        if slots == 0:
            continue
        check(items + 96 * slots <= len(data) and flags + slots <= len(data), 'Invalid entity pool')
        for index in range(slots):
            if data[flags + index] & 128:
                continue
            model = struct.unpack_from('<h', data, items + 96 * index + 86)[0]
            check(0 <= model < game.model_count, 'Invalid pool model')
            count += bool(game.model(model))
    check(count and count == sum(1 for _ in game.entities()), 'Entity pool coverage mismatch')
    print('Checked', count, 'entity records against the PS2 pool layout', flush=True)


def entrances(scan, swaps, areas, rows, stores=()):
    """Read the resident paired door arrays and swap registration arguments."""
    routes, omitted = [], []
    registers = {}
    by_key = {key: dim for key, state, dim, *_ in swaps if state == 1}

    def pair(name, dim, a, b, width, *, model_exit=False):
        if dim not in areas:
            omitted.append(name)
            return
        for start, dest, origin, target in ((a, b, 0, areas[dim]), (b, a, areas[dim], 0)):
            x, y, z, heading = dest
            # Script headings point into the destination. A shop model's
            # embedded exit marker instead faces the wall.
            facing = (heading + (180 if model_exit and target else 0)) % 360
            angle = math.radians(facing)
            landing = (x - 2 * math.sin(angle), y + 2 * math.cos(angle), z, facing)
            routes.append([name, origin, *start[:3], width, 1.2, start[3], target, *landing])

    for line in scan.splitlines():
        fields = line.split()
        if len(fields) < 6 or fields[1] != b'm=-1':
            continue
        if fields[3] == b'op=0005' and fields[4].startswith(b'$'):
            slot = int(fields[4].split(b'=')[0][1:])
            if 1954 <= slot < 2010 and slot not in registers:
                registers[slot] = float(fields[5])
        if fields[3] == b'op=037b' and len(fields) >= 16 and fields[6].startswith(b'"SH_SH'):
            key = int(fields[7]) & 0xffffffff
            points = list(map(float, fields[8:16]))
            label = fields[5].strip(b'"').decode('ascii')
            pair('ARMYH' if label == 'ARMYB' else label, by_key.get(key), points[:4], points[4:], 1.5)
    check(len(registers) == 56, 'Incomplete mall entrance table')
    for i in range(7):
        points = [registers[1954 + i + col * 7] for col in range(8)]
        pair(f'MALL{i + 1}', MALL_SCOPE[1], points[:4], points[4:], 4)
    for shop in stores:
        pair(shop['id'], shop['sourceDimension'], shop['entry'], shop['exit'], 2, model_exit=True)
    return routes, omitted


def convert_world(ctx):
    disc = load_disc(ctx.image, True)
    game = GameData(disc)
    check_pools(game)
    convert.disc_names = DiscNames(ctx.names.read_text(encoding='utf8'), game.data)
    convert.LINKS = ctx.links
    spawn = spawn_record((disc / 'MAIN.SCM').read_bytes())
    player_world.generate(game, disc, ctx.base, spawn['position'],
                          SimpleNamespace(sa=ctx.host, radius=320, first_id=19000, z_offset=0))
    scan = subprocess.check_output([ctx.scanner, 'scan', ctx.data, 'all'], timeout=120)
    disc.files['BEACH.LVZ'] = Disc(ctx.image).file('BEACH.LVZ')
    stores = shops(scan, disc, game)
    city.build(source=ctx.host, output=ctx.city, base_dir=ctx.base, image=ctx.image, shops=stores, scan=scan)
    world = json.loads((ctx.city / 'world.json').read_text())
    world_index.compile_world(output=ctx.city, source=ctx.host,
                              entrances=lambda areas, rows: entrances(scan, world['swaps'], areas, rows, stores))
    script_assets.export(iso_path=ctx.image, scanner=ctx.scanner, data=ctx.data,
                         city_path=ctx.city / 'city.ide', host=ctx.host, output=ctx.objects)
    maps = ctx.out / 'data/maps'
    info = json.loads((ctx.city / 'index.json').read_text())
    for name in [*info['ipl'], 'index.json', 'city.ide', 'rooms.tsv', 'enex.tsv', 'shells.tsv']:
        shutil.copyfile(ctx.city / name, maps / name)
    shutil.copyfile(ctx.base / 'baxter.ipl', maps / 'baxter.ipl')
    script_assets.merge_object_profiles(ctx.city, ctx.objects, ctx.out / 'data/object.dat')
    (ctx.city / 'city.img').replace(ctx.out / 'models/city.img')
    apply_surface_light(ctx.out / 'models/city.img')
