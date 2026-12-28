"""Compatibility imports for older tool scripts."""
if not __package__:
    import sys as _sys
    from pathlib import Path as _Path
    _sys.path.insert(0, str(_Path(__file__).resolve().parents[1]))
from tools.Assets.player_world import *
