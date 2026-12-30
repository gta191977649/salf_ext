"""Convert PS2 LCS world tables, paths and script data without editing any instruction."""
import math

from tools.Assets.disc import check, inspect_scm, u32
from tools.Installer.lcs_disc import fields, name
from tools.Installer.lcs_models import vehicles


def write_rows(path, rows):
    path.write_text(''.join('\t'.join(map(str, row)) + '\n' for row in rows), encoding='ascii')


def zones(game, folder):
    # PS2 LCS CTheZones and 56-byte CZone. Slot zero holds the engine's world bounds.
    zones = u32(game, 72)
    for label, pointer, total in (('navig', 8, 20), ('info', 12, 22), ('map', 28, 104)):
        start = u32(game, zones + pointer)
        count, = fields(game, zones + total, 'H')
        check(0 < count <= 1024 and start+56*count <= len(game), 'Bad LCS zone array')
        rows = [('zone',)]
        for index in range(1, count):
            key, *box, kind, level = fields(game, start+index*56, '8s6fii')
            check(all(map(math.isfinite, box)), 'Invalid zone bounds')
            rows.append((name(key), kind, *box, level))
        rows.append(('end',))
        write_rows(folder/(label+'.zon'), rows)


def pedestrian_groups(game, folder):
    # SLUS-21423 ResourceImage::pedGroups, 37 groups of 16 PS2 model slots.
    groups = u32(game, 0x20 + 37 * 4)
    rows = [fields(game, groups + 64*i, '16i') for i in range(37)]
    check(all(0 < slot < 130 for row in rows for slot in row), 'Invalid LCS pedestrian group')
    folder.mkdir(parents=True, exist_ok=True)
    write_rows(folder/'pedgrp.dat', rows)


def paths(game, folder):
    # LCS CPathFind owns five arrays. Connections carry two flags in the high bits.
    folder.mkdir(exist_ok=True)
    nodes, lanes, links, costs, refs, total, cars, peds, _, count, car_edges, _, lane_count = fields(
        game, u32(game, 32), '8I4HI')
    check(total == cars + peds and car_edges == 2*lane_count, 'Invalid path counts')
    roads, foot, edges = [], [], []
    for i in range(total):
        x, y, z, first, width, group, flags, behavior, spawn = fields(game, nodes+20*i+4, '3h2xH5B')
        n = flags & 15
        check(first == len(edges) and first+n <= count, 'Invalid path adjacency')
        (roads if i < cars else foot).append((i, x/8, y/8, z/8, first, n, width, group, flags, behavior, spawn))
        for j in range(first, first+n):
            raw = fields(game, links+2*j, 'H')[0]
            dest = raw & 0x3fff
            lane = fields(game, refs+2*j, 'H')[0] if j < car_edges else -1
            check(dest < total and (dest < cars) == (i < cars) and lane < lane_count, 'Invalid path link')
            edges.append((i, dest, raw >> 14, game[costs+j], lane))
    check(len(edges) == count, 'Missing path connections')
    write_rows(folder/'roads.dat', roads)
    write_rows(folder/'ped.dat', foot)
    write_rows(folder/'edges.tsv', edges)
    (folder/'lanes.bin').write_bytes(game[lanes:lanes+12*lane_count])


def climate(game, folder):
    # LCS CTimeCycle has neither PS2 VCS radiosity nor blur strength/offset fields.
    start = u32(game, 176)+640
    raw = game[start:start+54*192]
    (folder.parent/'.install/timecyc.bin').write_bytes(raw)
    rows = []
    for weather in range(8):
        for hour in range(24):
            key = hour*8+weather
            row = [raw[k*192+key] for k in range(33)]
            row.extend(fields(raw, k*192+2*key, 'h')[0] for k in (33, 35))
            row.extend(raw[k*192+key] for k in range(37, 54))
            for index in (27, 28, 29, 35):
                row[index] /= 10
            rows.append(row)
    write_rows(folder/'timecyc.dat', rows)
    from ps2 import Water
    p = u32(game, 164)
    count, zs = fields(game, p, '2I')
    grid = Water(fields(game, zs, f'{count}f'), game[p+12:p+4108], game[p+4108:p+20492])
    check(0 < count <= 48 and all(i < count or i & 128 for i in grid.fine), 'Invalid water grid')
    with (folder/'water.dat').open('w', encoding='ascii') as output:
        print('processed', file=output)
        for x, y, right, top, z in grid.rectangles():
            for j in (y, top):
                for i in (x, right):
                    print(32*i-2048, 32*j-2048, z, 0, 0, 0, 0, end=' ', file=output)
            print(1, file=output)


def tables(disc, out):
    data = out/'data'
    (data/'script').mkdir(parents=True, exist_ok=True)
    (out/'.install').mkdir(exist_ok=True)
    (out/'text').mkdir(exist_ok=True)
    meta = inspect_scm(disc.script, title='lcs')
    check(len(meta['missions']) == 118, 'Invalid LCS mission table')
    (data/'main.scm').write_bytes(disc.script)
    (data/'script/missions.sha256').write_bytes(b''.join(bytes.fromhex(segment['sha256'])
                                                       for segment in meta['missions']))
    (out/'.install/streams.tsv').write_text('\n'.join(disc.inventory())+'\n', encoding='ascii')
    gxt = disc.small('TEXT/ENGLISH.GXT')
    check(gxt[:4] == b'TABL' and u32(gxt, 4) % 12 == 0, 'Invalid LCS GXT index')
    (out/'text/english.gxt').write_bytes(gxt)
    for member in ('train.dat', 'train2.dat'):
        (data/member).write_bytes(disc.small('DATA/' + member))
    vehicles(disc, data)
    zones(disc.game, data)
    paths(disc.game, data/'paths')
    climate(disc.game, data)
    for variant in range(2):
        table = u32(disc.game, u32(disc.game, 188)+4*variant)
        rows = [(i, *fields(disc.game, table+112*i, 'if4I'), *fields(disc.game, table+112*i+96, 'iiII'))
                for i in range(37)]
        write_rows(data/('weapon_multi.dat' if variant else 'weapon.dat'), rows)
