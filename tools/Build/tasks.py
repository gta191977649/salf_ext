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
    if re.search(rb"(?im)^[ \t]*VCS\.YCbCrCorrection[ \t]*=", data):
        return
    newline = b"\r\n" if b"\r\n" in data else b"\n"
    with path.open("ab") as output:
        output.write(newline.join([b"", b"; Vice City Stories",
                                   b"; PS2 Color Correction (0 = off, 1 = on).",
                                   b"VCS.YCbCrCorrection                = 0", b""]))


def install():
    run(sys.executable, "-B", "-m", "tools.Build.sandbox", "--check-host")
    install_display_setting(GAME / "scripts/SALF.ini")
    ui = Path("D:/dev/roadwars_godot/platform/godot/third_party/imgui")
    targets = {
        BUILD / "vcs.modloader.dll": GAME / "modloader/.data/plugins/salf/vcs.modloader.dll",
        ROOT / "vendor/imgui-console/LICENSE.txt": GAME / "imgui-console-LICENSE.txt",
        ui / "LICENSE.txt": GAME / "imgui-LICENSE.txt",
        BUILD / "StoriesInstaller.exe": GAME / "scripts/StoriesInstaller.exe",
        BUILD / "SALF.STORIES.asi": GAME / "scripts/SALF.STORIES.asi",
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
    run(sys.executable, "-B", "-m", "tools.Validation.check_traffic")
    run(sys.executable, "-B", "-m", "unittest", "discover", "-s", "tests", "-v")


if __name__ == "__main__":
    {"install": install, "test": test}[sys.argv[1]]()
