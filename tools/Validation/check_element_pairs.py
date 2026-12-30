"""Validate assisted vehicle identity and menu switching. No mission credit."""
import argparse
from pathlib import Path
import re
import zlib

from tools.Installer.model_slots import definitions

from tools.Assets.disc import ROOT, check
from tools.Validation.check_stories import ordered


def check_models(pid, leg, title):
    host = ROOT/'build/sandbox'
    stock = definitions(host, host)
    active = definitions(host, host/'update'/('gta' + title.lower()))
    path = ROOT/'build'/f'element-models-{pid}-{leg}.tsv'
    actual = dict(tuple(map(int, row.split())) for row in path.read_text('ascii').splitlines())
    for slot, rows in stock.items():
        check(active.get(slot) == rows, f'Changed SA definition {slot}')
    for slot, rows in active.items():
        names = {r[1] for r in rows}
        if slot == 0:
            names.add('player')
        expected = {zlib.crc32(name.upper().encode('ascii')) ^ 0xffffffff for name in names}
        # SA clears the keys of unoccupied dynamic slots after reading IDEs.
        if slot in stock and (290 <= slot <= 319 or 384 <= slot <= 397):
            expected.add(0xffffffff)
        check(actual.get(slot) in expected, f'{title} wrong runtime model {slot} {names}: {actual.get(slot)}')
    print(f'Leg {leg} {title}: {len(stock)} stock, {len(active) - len(stock)} Stories model IDs verified')


def inspect(log, pid, modded=False):
    marker = f'HOST attaching pid={pid} '
    check(marker in log, 'Missing requested host session')
    session = log.rsplit(marker, 1)[1].split('\nHOST attaching pid=', 1)[0]
    check(not re.search(r'^(?:HOST FAIL|FAULT|HALT|BLOCKED|ASSERT|FAILED)\b|^ELEMENT TEST .*ok=0',
                        session, re.M), 'Host or element probe failed')
    ordered(session, 'INIT player ready', 'STORIES TEST cancelled pack=4 screen=1',
            'STORIES TEST confirmed from=4 to=5', 'INIT LCS player ready',
            'STORIES TEST confirmed from=5 to=4', 'INIT player ready',
            'STORIES TEST end pack=4 legs=2 capture=0')
    segments = re.split(r'^PACK world id=', session, flags=re.M)[1:]
    check(len(segments) == 3, 'Unexpected number of game worlds')
    for leg, (segment, title, pack, ids) in enumerate(zip(
            segments, ['VCS', 'LCS', 'VCS'], [4, 5, 4], [(233, 247), (170, 171), (233, 247)])):
        world = re.match(r'(\d+) request=DATA\\GTA\.DAT mounted=update\\gta(\w+)\\data\\gta.dat mods=(\d+)\n',
                         segment, re.I)
        check(world and int(world[1]) == pack and world[2].upper() == title, 'Wrong active manifest')
        check(bool(int(world[3])) == modded, 'Unexpected Mod Loader selection')
        check_models(pid, leg, title)
        if 'DOOR TEST source=' in session:
            source, opening, closing = (171, 219, 218) if title == 'VCS' else (152, 230, 229)
            for ratio, event, sample in [(1, 'open', opening), (0, 'close', closing)]:
                ordered(segment, rf'DOOR TEST source={source} handle=\d+ request={ratio} observed={ratio}',
                        f'SFX door title={title} source={source} event={event} kind=0 sample={sample}',
                        rf'SFX PS2 slot=19 sound=\d+ sample={sample} rate=\d+ bytes=\d+ loop=-1 ok=1 title={title}')
            if title == 'LCS':
                matches = re.findall(r'GARAGE TEST source=\d+ model=\d+ live=1 garage=(\d+)', segment)
                check(set(map(int, matches)) == set(range(18)) - {6}, 'Unbound LCS garage door')
                check('GARAGE TEST garages=18 doorModels=17' in segment, 'Incomplete garage test')
        if 'RIG TEST create source=' in session:
            expected = '111 created=111 axles=71' if title == 'VCS' else '87 created=85 axles=62'
            check(f'RIG TEST title={title} streamed={expected}' in segment, 'Incomplete vehicle creation sweep')
            if title == 'LCS':
                check('RIG TEST wheels source=152 front=0.370306 rear=0.370306' in segment,
                      'Kuruma suspension rays do not reach the rendered tire edge')
        pairs = re.findall(r'^ELEMENT TEST source=(\d+) model=(\d+) handle=(\d+) type=(\d+) '
                           r'mass=([\d.]+) thrust=([\d.-]+) bound=1$', segment, re.M)
        check(tuple(int(row[0]) for row in pairs) == ids and len({r[2] for r in pairs}) == 2,
              f'Invalid vehicle pair for {title}')
        if title == 'VCS':
            check(all(int(row[3]) == 5 for row in pairs), 'Expected two CBoat instances')
            expected = (1.0625 if modded else 1., .66)
            check(tuple(round(float(row[5]), 5) for row in pairs) == expected, 'Unexpected thrust')
        else:
            check(all(int(model) == 27000 + int(source) and kind == '0'
                      for source, model, _, kind, *_ in pairs), 'LCS vans must use separate Stories models')
            expected = (3501. if modded else 3500., 3500.)
            check(tuple(float(row[4]) for row in pairs) == expected, 'Unexpected van mass')
            ordered(segment, r'ELEMENT TEST damage source=609 model=\d+ effect=1 before=\w+ after=\w+ ok=1',
                    r'ELEMENT TEST damage source=536 model=\d+ effect=20 before=\w+ after=\w+ ok=1',
                    'ELEMENT TEST title=LCS pool=Dummy mapped=2364 active=2364')
        ordered(segment, r'ELEMENT TEST player pickups=346/\d+ objects=1238/\d+ ok=1',
                r'ELEMENT TEST rockets stock=\d+ story=\d+ ok=1')
        for pool in ('Building', 'Dummy'):
            counts = re.search(rf'^ELEMENT TEST title={title} pool={pool} mapped=(\d+) active=(\d+)$',
                               segment, re.M)
            check(counts and 0 < int(counts[1]) <= int(counts[2]), f'{title} missing {pool} bindings')
        expected_stock = ('car=473 ped=20/25020 gun=346/26346 map=5816/18168' if title == 'VCS' else
                          'car=498 ped=25/28025 gun=346/26274 map=18365/20379')
        check('ELEMENT TEST stock ' + expected_stock + ' ok=1' in segment, f'Stock isolation failed for {title}')
        ped, visuals = (8, 6) if title == 'VCS' else (1, 5)
        ordered(segment, rf'ELEMENT TEST driver source={ped} actor=\d+ entered=1 exited=1 released=1',
                f'ELEMENT TEST pickup visuals title={title} loaded={visuals}',
                f'ELEMENT TEST vehicle pair title={title} ok=1',
                *[rf'ELEMENT TEST title={title} pool={kind} mapped=\d+ active=\d+'
                  for kind in ('Building', 'Dummy', 'Object')],
                rf'STORIES TEST leg={leg} pack={pack} title={title} .*')
    return 'Assisted stock coexistence, pickups, projectiles, drivers, world bindings and VCS/LCS/VCS switching passed'


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('pid', type=int)
    parser.add_argument('--log', type=Path, default=ROOT/'build/sandbox/host.log')
    parser.add_argument('--modded', action='store_true')
    args = parser.parse_args()
    print(inspect(args.log.read_text(encoding='utf8', errors='replace'), args.pid, args.modded))
