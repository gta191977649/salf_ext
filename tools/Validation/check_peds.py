"""Validate the head-local transform recorded by the in-game PedTest driver."""

import argparse
from pathlib import Path
import re

import numpy as np

from tools.Assets.disc import ROOT, check
from tools.Assets.ped_skeleton import neutral, rotation


def inspect(log):
    text = log.read_text(encoding='utf8', errors='replace')
    check('PED_TEST end' in text, 'incomplete PedTest')
    rest = rotation(neutral((ROOT / 'build/sandbox/anim/ped.ifp').read_bytes()))
    samples = re.findall(r'^PED_TEST model=(\d+) ms=(\d+) y=(\S+) relative (.+)$', text, re.M)
    for model in (25014, 25015, 25027):
        rows = [np.fromstring(f'{t} {y} {values}', sep=' ')
                for actor, t, y, values in samples if int(actor) == model]
        check(len(rows) > 12, f'missing samples for model {model}')
        data = np.stack(rows)
        check(data.shape[1] == 14 and np.isfinite(data).all(), 'invalid transform')
        ms, y = data[:, 0], data[:, 1]
        check(y[-1] - y[0] > .4, 'walk did not move the ped')
        basis = data[:, 2:11].reshape(-1, 3, 3).transpose(0, 2, 1)
        check(np.allclose(np.linalg.det(basis), 1, atol=.01), 'invalid jaw basis')
        angle = np.degrees(np.arccos(np.clip(((basis * rest).sum((1, 2)) - 1) / 2, -1, 1)))
        peaks = []
        for begin, end in [(400, 1050), (1300, 4000), (4300, 5100), (6200, 7400)]:
            interval = angle[(ms >= begin) & (ms < end)]
            check(len(interval) >= 3, f'missing interval at {begin}')
            peaks.append(float(interval.max()))
        idle, talk, pose, walk = peaks
        print(f'{model}  idle {idle:.2f}  talk {talk:.2f}  VCS pose {pose:.2f}  walk {walk:.2f} degrees')
        check(max(idle, walk) < 2 and angle.max() < 25, 'jaw outside animation range')
        check(min(talk, pose) > 1, 'missing mouth motion')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', nargs='?', type=Path, default=ROOT / 'build/runtime.log')
    inspect(parser.parse_args().log)
