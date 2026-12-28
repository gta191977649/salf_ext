"""Compatibility entry point. Implementation in tools.Validation.check_mission."""
from pathlib import Path as _Path
import sys as _sys

if not __package__:
    _sys.path.insert(0, str(_Path(__file__).resolve().parents[1]))
if __name__ == "__main__":
    import runpy
    runpy.run_module("tools.Validation.check_mission", run_name="__main__")
else:
    from tools.Validation.check_mission import *
