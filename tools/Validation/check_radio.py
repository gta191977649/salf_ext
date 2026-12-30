"""Check one foreground VCS/LCS/VCS sweep against the US PS2 dial names."""
import argparse
from pathlib import Path
import re

VCS = ('Flash FM', 'V Rock', 'Paradise', 'VCPR', 'VCFL Radio', 'The Wave 103',
       'Fresh 105 FM', 'Espantoso', 'Emotion 98.3')
LCS = ('HEAD RADIO', 'DOUBLE CLEF FM', 'K-JAH', 'RISE FM', 'LIPS 106',
       'RADIO DEL MUNDO', 'MSX 98', 'FLASHBACK FM', 'THE LIBERTY JAM', 'LCFR')


def session(log, pid):
    marker = f'HOST attaching pid={pid} '
    if marker not in log:
        raise ValueError(f'No sandbox run for PID {pid}')
    log = log.rsplit(marker, 1)[1].split('HOST attaching pid=', 1)[0]
    if re.search(r'^(?:HOST FAIL|FAULT|HALT)\b', log, re.M):
        raise ValueError('Sandbox run failed')
    return log


def inspect_hud(log, pid):
    entries = re.findall(r'^RADIO HUD native=(\d+) requested=(\d+) label=(.+)$', session(log, pid), re.M)
    if not entries or entries[0] != ('1', '1', VCS[0]):
        raise ValueError('Vehicle did not start on Flash FM')
    for native, requested, name in entries:
        slot = int(requested)
        if native != requested or not 1 <= slot <= len(VCS) or VCS[slot-1] != name:
            raise ValueError(f'Wrong vehicle HUD station {native}/{requested} {name}')
    if not set(VCS) <= {name for _, _, name in entries}:
        raise ValueError('Missing vehicle HUD stations')


def inspect(log, pid):
    log = session(log, pid)
    for leg, labels in enumerate((VCS, LCS, VCS)):
        entries = re.findall(rf'^RADIO TEST leg={leg} channel=(\d+) name=(.*?) first=(\d+) now=(\d+)$', log, re.M)
        if [(int(i), name) for i, name, _, _ in entries] != list(enumerate(labels)):
            raise ValueError(f'Wrong station names or incomplete dial on leg {leg}')
        if not all(65000 <= int(start) <= 69000 and int(end) - int(start) >= 200
                   for _, _, start, end in entries):
            raise ValueError(f'Incorrect seek or stalled SA clock on leg {leg}')
        if f'RADIO TEST end leg={leg} stations={len(labels)} off=Radio Off' not in log:
            raise ValueError(f'Radio Off unavailable on leg {leg}')
    if 'STORIES TEST end pack=4 legs=2 capture=0' not in log:
        raise ValueError('Incomplete return to Vice City')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('pid', type=int)
    parser.add_argument('--smoke', action='store_true', help='Check the HUD during a VCS smoke run')
    args = parser.parse_args()
    path = Path(__file__).resolve().parents[2] / 'build/sandbox/host.log'
    log = path.read_text(encoding='utf8', errors='replace')
    if args.smoke:
        inspect_hud(log, args.pid)
        print('Verified all nine native VCS vehicle HUD slots, starting with Flash FM.')
    else:
        inspect(log, args.pid)
        print('SA radio verified on VCS, LCS and VCS again (9 + 10 + 9 station clocks, labels and Radio Off).')
