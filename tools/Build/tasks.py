"""Ninja actions that run every time they are requested, even on a warm build."""
from pathlib import Path
import os
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
BUILD = ROOT / "build"
GAME = BUILD / "sandbox"


def run(*args):
    subprocess.run(args, cwd=ROOT, check=True)


def install_display_setting(path):
    if path.resolve() != path or path.stat().st_nlink != 1:
        raise ValueError(f"Expected a private sandbox config at {path}")
    data = path.read_bytes()
    if re.search(rb"(?im)^[ \t]*VCS\.YPbPr[ \t]*=", data):
        return
    newline = b"\r\n" if b"\r\n" in data else b"\n"
    with path.open("ab") as output:
        output.write(newline.join([b"", b"; Vice City Stories",
                                   b"; PS2 component colour filter. Set to 0 to disable.",
                                   b"VCS.YPbPr                          = 1", b""]))


def install():
    run(sys.executable, "-B", "-m", "tools.Build.sandbox", "--check")
    install_display_setting(GAME / "scripts/SALF.ini")
    pack = GAME / "update/gtavcs"
    run(sys.executable, "-B", "-m", "tools.Assets.media", BUILD)
    ui = Path("D:/dev/roadwars_godot/platform/godot/third_party/imgui")
    targets = {
        BUILD / "opcodes.txt": pack / "data/opcodes.txt",
        BUILD / "opcode_aliases.txt": pack / "data/opcode_aliases.txt",
        BUILD / "vcs.modloader.dll": GAME / "modloader/.data/plugins/salf/vcs.modloader.dll",
        ROOT / "vendor/imgui-console/LICENSE.txt": GAME / "imgui-console-LICENSE.txt",
        ui / "LICENSE.txt": GAME / "imgui-LICENSE.txt",
        BUILD / "SALF.VCS.asi": GAME / "scripts/SALF.VCS.asi",
        BUILD / "VCSDisplay.asi": GAME / "VCSDisplay.asi",
    }
    for src, dst in targets.items():
        if dst.resolve().parent != dst.parent or not dst.is_relative_to(GAME):
            raise ValueError(f"Unexpected deployment path {dst}")
        if dst.is_file() and src.read_bytes() == dst.read_bytes():
            continue
        temp = dst.with_name(f"{dst.name}.{os.getpid()}.new")
        with temp.open("xb") as out:
            with src.open("rb") as inp:
                shutil.copyfileobj(inp, out)
        try:
            temp.replace(dst)
        finally:
            temp.unlink(missing_ok=True)
        print("Installed", dst.relative_to(GAME))


def test():
    run(BUILD / "render_test.exe")
    run(BUILD / "call_test.exe")
    run(BUILD / "console_test.exe")
    run(BUILD / "save_test.exe")
    run(BUILD / "check_assets.exe", "--check")
    run(sys.executable, "-B", "-m", "unittest", "discover", "-s", "tests", "-v")


if __name__ == "__main__":
    {"install": install, "test": test}[sys.argv[1]]()
