"""Check one -SaveTest run from its engine and menu logs, without starting the game."""
import argparse
from pathlib import Path
import re
import struct
from tools.Assets.disc import ROOT, EXPECTED, check, sha

BUILD = ROOT/'build'
GAME = BUILD/'sandbox'
TAG = b'SALF.STORIES/1\0'


def ordered(text, *events):
    at = 0
    for event in events:
        pos = text.find(event, at)
        check(pos >= 0, 'missing or out of order: '+event)
        at = pos+len(event)


def verify(mode, runtime, host, slot, before=None):
    menus = host.read_text(encoding='utf8', errors='replace').rsplit('HOST installed profile=', 1)[-1]
    check(not re.search(r'^(?:HOST FAIL|FAULT|SLOTS refused)', menus, re.M), 'host or slot error')
    check(sha((GAME/'update/gtavcs/data/main.scm').read_bytes()) == EXPECTED, 'US MAIN.SCM mismatch')
    if mode == 'delete':
        ordered(menus, 'SLOTS open page=10 ', 'SLOTS success page=10 slot=8 replace=1')
        check(not slot.exists(), 'deleted slot still exists')
        return 'deleted'
    data = slot.read_bytes()
    encoded, checksum = data[:-64], data[-64:]
    check(encoded.startswith(TAG + b'\0') and checksum == sha(encoded).encode('ascii'), 'bad VCS save or checksum')
    pos = len(TAG) + 1
    for expected in (b'SLUS-21590', EXPECTED.encode('ascii')):
        length, = struct.unpack_from('<I', encoded, pos)
        check(encoded[pos + 4:pos + 4 + length] == expected, 'wrong Stories release or script')
        pos += 4 + length
    body = encoded[pos + 4:]
    check(struct.unpack_from('<I', encoded, pos)[0] == len(body), 'incorrect save size')
    log = runtime.read_text(encoding='utf8', errors='replace')
    check('mode=strict' in log, 'strict mode required')
    check(not re.search(r'^(?:HALT|BLOCKED|UNKNOWN|UNBOUND|ASSERT|FAILED|FROZEN|FAULT|PREVIEW|SAVE refused|MESSAGE M_FAIL)', log, re.M),
          'engine error, preview or failed mission')
    if mode == 'store':
        ordered(log, 'MESSAGE M_PASS ', 'SCORE before=0 delta=50 after=50', 'REGISTER JER_A01 ',
                'MISSION cleanup 7', 'PHASE 999 ', 'SAVE TEST approaching ')
    else:
        if mode == 'reload':
            reload_menu = menus.partition('SLOTS success page=9 slot=1')[2].partition('INIT restart pending=1')[0]
            check('INSTALL session cache hit' in reload_menu or 'INSTALL published receipt unchanged' in reload_menu,
                  'reload did not reuse verified assets')
            check('Verifying installed files' not in reload_menu and 'INSTALL verified ' not in reload_menu,
                  'reload repeated the full installation check')
            ordered(menus, 'INIT player ready', 'TEST pause load screen=9', 'SLOTS open page=9 ',
                    'SLOTS success page=9 slot=1', 'INIT restart pending=1', 'PACK VCSBOOT marker=VCS4 ok',
                    'INIT player ready')
        else:
            ordered(menus, 'SLOTS open page=9 ', 'SLOTS success page=9 slot=8')
        ordered(log, 'SAVE garages rebuilt=', 'CONTROL 1 INITSAV ', 'RADAR exterior radius=')
        # The player's slot can have different health from the automated test save.
        area, hp, cash, progress = struct.unpack_from('<i16xi4xi20xf', body)
        entrance_size = struct.unpack_from('<I', body, 60)[0]
        mission_length = struct.unpack_from('<I', body, 64 + entrance_size)[0]
        mission = body[68 + entrance_size:68 + entrance_size + mission_length].decode('ascii')
        ordered(log, 'SAVE read globals=1092 restart=MAIN', 'CONTROL 1 INITSAV ',
                f'SAVE restored cash={cash} area={area} mission={mission} control=1 opening=0',
                f'SAVE verify cash={cash} area={area} hp={hp} progress={progress:g} ')
        check('SEGMENT id=7 ' not in log, 'loaded the opening mission on resume')
    if mode not in ('resume', 'reload'):
        cancel = mode == 'resume-cancel'
        ordered(log, 'SAVE pickup event=collected ', 'SAVE activate SAFEHOU ', 'op=0260',
                'SAVE capture mission=JER_A01 cash=50 area=110 ', f'SAVE finished committed={int(not cancel)}',
                'CONTROL 1 SAFEHOU ')
        ordered(menus, 'SLOTS open page=16 ', 'SLOTS close page=16 ')
        if cancel:
            check('SLOTS success page=16' not in menus, 'cancel wrote a slot')
        else:
            check('SLOTS success page=16 slot=8 ' in menus, 'missing commit')
        if mode != 'store':
            ordered(log, 'op=0479 ', 'SAVE post-menu control=1 cash=50 ', ' active=0',
                    'CONTROL 0 SAFEHOU ', 'AREA 0 xyz=', 'op=047a ', 'CONTROL 1 SAFEHOU ',
                    'GROUND after-load-exit ', 'area=0 collision=1')
    if before:
        check(not before.samefile(slot), 'specify a separate pre-test copy')
        check((before.read_bytes() == data) == (mode in ('resume','resume-cancel','reload')), 'unexpected slot change')
    return sha(data)


if __name__ == '__main__':
    cli = argparse.ArgumentParser()
    cli.add_argument('mode', choices=['store','resume','resume-cycle','resume-cancel','reload','delete'])
    cli.add_argument('--runtime', type=Path, default=BUILD/'runtime.log')
    cli.add_argument('--host', type=Path, default=GAME/'host.log')
    cli.add_argument('--slot', type=Path)
    cli.add_argument('--before', type=Path, help='compare with a copy from before the test')
    args = cli.parse_args()
    if not args.slot:
        args.slot = BUILD/'save-regression'/('GTAVCSsf1.b' if args.mode == 'reload' else 'GTAVCSsf8.b')
    digest = verify(**vars(args))
    print('PASS VCS', args.mode, digest)
