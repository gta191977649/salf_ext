"""Adapt the standalone librwgta exporter to SA's native D3D9 texture platform."""
from pathlib import Path
import sys

source, dest = map(Path, sys.argv[1:])
text = source.read_text(encoding='utf8')
if text.count('rw::platform = PLATFORM_D3D8;') != 1:
    raise ValueError('Unexpected storiesconv entry point')
dest.write_text(text.replace('rw::platform = PLATFORM_D3D8;', 'rw::platform = PLATFORM_D3D9;'), encoding='utf8')
