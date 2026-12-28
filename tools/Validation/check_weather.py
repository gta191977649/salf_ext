"""Validate real SA engine samples after a -MenuTest -WeatherTest run."""
from pathlib import Path
import argparse
import re

from tools.Validation.check_run import inspect
from tools.Assets.disc import ROOT, check


def verify_views(log, previous):
    views = list(re.finditer(
        r'^WATERLINE TEST shot=(\d+) cameraZ=(\S+) underwater=(\S+) sun=(\S+),(\S+) postfx=(\d+)'
        r' solarAlpha=(\d+),(\d+) masked=(\d+)',
        log, re.M))
    check([int(view[1]) for view in views] == list(range(10, 25)), 'incomplete camera sweep')
    check('SUN coronastar=vcparticle' in log, 'missing VCS sun texture')
    for index in (0, 1, 5, 6, 7, 8, 9):
        view = views[index]
        check(int(view[7]) > 0 and int(view[8]) > 0 and int(view[9]) == 0,
              f'missing visible EXTRASUNNY coronas in shot {view[1]}')
    check(float(views[4][4]) >= 1e6, 'sun visible while submerged')
    counts = [previous] + [int(view[6]) for view in views]
    check(all(b > a for a, b in zip(counts, counts[1:])), 'post effects stopped at the waterline')
    depth = [float(view[3]) for view in views]
    check(depth[2] < .1 and depth[4] > .9 and depth[5] < .1, 'camera did not submerge and resurface')
    x, y = float(views[0][4]), float(views[0][5])
    check(0 < x < 16384 and 0 < y < 16384, 'sun projection missing')
    check(float(views[1][4]) > 1.4 * x, 'offset camera did not move the sun')
    for view in views[6:]:
        check(abs(float(view[4]) - x) < 2 and abs(float(view[5]) - y) < 3,
              f'camera missed the sun in shot {view[1]}')
    check(re.search(r'^CLIMATE .* forced=-1 ',log[views[-1].end():],re.M), 'weather not released')
    return counts[-1]


def verify(path):
    report = inspect(path, require_input=True)
    log = path.read_text(encoding='utf8', errors='replace')
    check('CUTS anim/cuts.img scene=JERA1 clips=7 captions=34' in log, 'missing cuts.img playback')
    check('rows=192 cycle=256' in log, 'missing VCS climate')
    pack = ROOT/'build/sandbox/update/gtavcs'
    rows = [list(map(float, line.split())) for line in
            (pack/'data/timecyc.dat').read_text('ascii').splitlines()
            if line.strip() and not line.lstrip().startswith('//')]
    check(len(rows)==192 and all(len(row)==56 for row in rows), 'invalid DAT layout')
    pattern = (r'^WEATHER TEST id=(\d+) h=(\d+) sky=(\d+),(\d+),(\d+) clip=([\d.]+)'
               r' postfx=(\d+)')
    samples = list(re.finditer(pattern,log,re.M))
    order = [(w,12) for w in range(8)] + [(4,6),(4,23)]
    check(len(samples)==len(order),'incomplete weather probe or missing VCS post effects')
    counts = [int(sample[7]) for sample in samples]
    check('POSTFX fallback' not in log, 'VCS post effects fell back to the host')
    check(counts[0] > 0 and all(b > a for a, b in zip(counts, counts[1:])), 'post effects stopped drawing')
    for (weather,hour), match in zip(order,samples):
        w,h,r,g,b = map(int,match.groups()[:5])
        check((w,h)==(weather,hour),'unexpected weather state')
        current, following = rows[24*w+h], rows[24*w+(h+1)%24]
        # The probe reads the engine after 450 real ms. The game clock keeps
        # running, so require a common interpolation point in the first minute.
        def expected(second):
            def channel(k):
                return current[k] + (following[k]-current[k])*second/3600
            return (abs(channel(33)-float(match[6])) < .01 and
                    all(abs(channel(k)-value)<=.501 for k,value in enumerate((r,g,b),15)))
        check(any(expected(s) for s in range(60)), f'engine colour or far clip mismatch {w} at {h}')
    final_count = verify_views(log, counts[-1])
    print(f"PASS cuts.img, {report['displacement']} m movement, {len(samples)} sky/far clip samples, "
          f"15 sun/waterline samples, {final_count} VCS post-effect frames, release")


if __name__=='__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('log',type=Path,nargs='?',default=ROOT/'build/runtime.log')
    verify(parser.parse_args().log)

