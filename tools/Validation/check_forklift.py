"""Validate the warehouse sequence and HUD samples in a PHI_A02 test log."""
import argparse
import re
import statistics
from pathlib import Path


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def inspect(log):
    # Only offline assertions identify the disc mission and its variables.
    start = log.find('MESSAGE PHI2_O1 ')
    end = log.find('REGISTER PHI_A02 host=PHI_A02', start)
    require(0 <= start < end, 'Missing truck objective or mission registration')
    trace = log[start:end]
    require(not re.search(r'^(?:ASSERT|HALT|FAULT|MISSING|MESSAGE M_FAIL)\b', trace, re.M),
            'Script fault or failed attempt in forklift run')
    blast = re.search(r'm=47 .*?op=013c .*? 6$', trace, re.M)
    marker = re.search(r'^BLIP .*?m=47 .*?op=00c0 \$5357=(\d+)', trace, re.M)
    require(blast and marker and blast.end() < marker.start(), 'Warehouse explosion or marker missing')
    require(trace[blast.end():marker.start()].count('TEST shot ms=') >= 2,
            'No camera observations after warehouse explosion')
    vehicle = re.findall(rf'^TEST vehicle {marker[1]} driver=\d+ health=(\d+) .*? lift=(\d+)', trace, re.M)
    require(vehicle and min(int(hp) for hp, _ in vehicle) > 0, 'Missing or destroyed forklift')
    require(len({level for _, level in vehicle}) > 1, 'No observed fork travel')
    require(trace.count('MESSAGE PHI2_O5 ') >= 4 and trace.count('MESSAGE PHI2_O6 ') >= 3,
            'Missing crate loading objectives')
    require('MISSION_TUNE complete' in log[end:], 'Missing mission completion sound')
    label = re.search(r'op=024d \$(\d+)=\S+ 1 "PHI2_TE"', trace)
    require(label, 'Temperature counter was never created')
    samples = [tuple(map(int, row)) for row in re.findall(
        rf'^TEST counter ms=(\d+) index={label[1]} raw=(-?\d+) percent=(\d+) draws=(\d+)', trace, re.M)]
    require(len(samples) >= 10 and samples[0][2] < samples[-1][2], 'Insufficient temperature observations')
    require(all(percent == min(100, max(0, raw)) for _, raw, percent, _ in samples),
            'HUD differs from the script variable')
    # Cinematic cuts hide the HUD. Exclude those intervals from draw rate estimates.
    rates = [b[3] * 1000 / (b[0] - a[0]) for a, b in zip(samples, samples[1:]) if 1000 <= b[0] - a[0] < 1500]
    require(rates, 'Missing uninterrupted HUD intervals')
    mode = 'preview' if 'PREVIEW segment=' in log else 'campaign'
    return (f'{mode} PHI_A02, {len(samples)} samples, {samples[0][2]} to {samples[-1][2]} percent, '
            f'{(samples[-1][0] - samples[0][0]) / 1000:.2f} game seconds including cuts, '
            f'{statistics.median(rates):.1f} median HUD draws/s')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path)
    print(inspect(parser.parse_args().log.read_text(encoding='utf-8', errors='replace')))
