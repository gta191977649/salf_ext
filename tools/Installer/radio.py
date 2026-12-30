"""Publish a Stories station dial without transcoding or copying PS2 streams."""
from argparse import ArgumentParser
from pathlib import Path
import re
from tempfile import TemporaryDirectory

CATALOG = 'audio/config/radio.dat'
LIBERTY = 'head double kjah rise lips mundo msx flash lcj lcfr'.split()
ZONES = 'AMB_BIKR CONSTRCT PHILCOL MALL_1 MALL_2 MALL_3 MALL_4 MALL_5 CROWD'.split()


def catalog(audio, title):
    if title not in ('VCS', 'LCS'):
        raise ValueError('Unknown Stories title')
    vcs = title == 'VCS'
    names = LIBERTY
    if vcs:
        names = []
        for line in (audio/'radio.tsv').read_text('ascii').splitlines():
            slot, name, size = line.split()
            if int(slot) != len(names) or not re.fullmatch('[A-Z]+', name):
                raise ValueError('Invalid VCS station table')
            names.append(name)
        if len(names) != 9:
            raise ValueError('Incomplete VCS station table')
    rows = ['# Stream paths are relative to the AUDIO declaration.', 'stations']

    def stream(i, folder, name, key='-'):
        relative = f'{folder}/{name}.vb'
        size = (audio/relative).stat().st_size
        if not 0 < size <= 0x7fffffff or size % 16384:
            raise ValueError(f'Invalid station {name}')
        rows.append(f'{i}, {key}, {relative}')

    for i, name in enumerate(names):
        stream(i, 'streams' if vcs else 'music', name, f'FEA_FM{i}')
    rows.extend(['end', 'off', f'{len(names)}, FEA_NON', 'end'])
    if vcs:
        rows.append('zones')
        for i, name in enumerate(ZONES, 21):
            stream(i, 'streams', name)
        rows.append('end')
    rows.append('news')
    for i in range(20 if vcs else 14):
        stream(i+33, 'streams' if vcs else 'news', f'NEWS_{i+1}' if vcs else 'news_' + chr(97+i))
    return '\n'.join(rows + ['end', ''])


def upgrade(package):
    root = package.resolve(strict=True)
    host = root.parents[1]
    manifest = root/'data/gta.dat'
    before = manifest.read_bytes()
    lines = before.decode('ascii').splitlines()
    if any(line.startswith('#STORIES RADIO ') for line in lines):
        return
    title, = [line.split()[2] for line in lines if line.startswith('#STORIES GAME ')]
    ref, = [line for line in lines if line.startswith('#STORIES AUDIO ')]
    audio = (host/ref.split()[2]).resolve(strict=True)
    target = root/CATALOG
    if not audio.is_relative_to(root) or not target.resolve().is_relative_to(root):
        raise ValueError('Invalid Stories audio path')
    text = catalog(audio, title)
    path = str(target.relative_to(host)).replace('/', '\\').upper()
    lines.insert(lines.index(ref)+1, '#STORIES RADIO ' + path)
    with TemporaryDirectory(dir=root) as folder:
        temp = Path(folder)/'gta.dat'
        temp.write_text('\n'.join(lines)+'\n', 'ascii')
        target.parent.mkdir(parents=True, exist_ok=True)
        if not target.exists():
            staged = Path(folder)/'radio.dat'
            staged.write_text(text, 'ascii')
            staged.replace(target)
        if before != manifest.read_bytes():
            raise ValueError('Concurrent manifest change')
        temp.replace(manifest)
    print('Added', path)


if __name__ == '__main__':
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('packages', type=Path, nargs='+')
    for package in parser.parse_args().packages:
        upgrade(package)
