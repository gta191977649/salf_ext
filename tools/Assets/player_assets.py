"""Convert the opening player and Fort Baxter district from a local US VCS PS2 ISO."""
import argparse
from collections import Counter
import hashlib
import io
import json
import math
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
DEFAULT_ISO = Path(r"D:\ps2_game\Grand Theft Auto - Vice City Stories (USA).iso")
DEFAULT_COMPILER = Path(r"D:\Game\vcs_recomp\build\build-tools\llvm-mingw-20261020-ucrt-x86_64\bin\i686-w64-mingw32-clang++.exe")
# SLUS-21590 v1.00. Verify each source before handing it to the native converter.
DIGESTS = {
    "PS2/GAME.DTZ": "570a7504048e8a0187b04b20fec63fc57c404c74b84e7d3ee19df8daab1a365b",
    "GTA3PS2.IMG": "a4de99ed3e96c4751b5573ab1d5b9680fba587b52b918bd98f993105dd9eb39e",
    "MAIN.SCM": "3cd356b27e6abedbcc59422840d96d31685f9de6911f9b968e544d5ce1ffdb32",
    "MAINLA.LVZ": "6c7bab7a12d0b61ddd9c527ba5b4a6cf5f0e89593edda2fcf02a693a805e1e6e",
    "MAINLA.IMG": "34048583db8d818e1bcaa69ed4160766ca0ddee287251fce71bbf629bb733c4c",
}


def require(ok, message):
    if not ok:
        raise ValueError(message)


def sha(blob):
    return hashlib.sha256(blob).hexdigest()


class DiscFile:
    """Read-only view for the local conversion library's Path interface."""
    def __init__(self, files, name=""):
        self.files = files
        self.name = name

    def __truediv__(self, part):
        return DiscFile(self.files, (self.name + "/" + part).lstrip("/"))

    def read_bytes(self):
        return self.files[self.name]

    def open(self, mode):
        require(mode == "rb", "ISO is read-only")
        return io.BytesIO(self.read_bytes())


def load_disc(path, world):
    from tools.Assets.disc import Disc
    iso = Disc(path)
    files = {}
    for name, digest in DIGESTS.items():
        if not world and name.startswith("MAINLA."):
            continue
        blob = iso.file(name)
        require(sha(blob) == digest, f"Unverified SLUS-21590 data: {name}")
        files[name] = blob
    return DiscFile(files)


def spawn_record(scm):
    # Read CREATE_PLAYER's typed coordinates directly from the supported INITPLA.
    from tools.Assets.disc import inspect_scm
    task = 4
    section = inspect_scm(scm)["missions"][task]
    start = section["file_offset"]
    require(scm.startswith(b"\x38\x02\x0aINITPLA\0", start), "Unexpected INITPLA")
    pattern = rb"\x28\x00\x01\x09(.{4})\x09(.{4})\x09(.{4})([\xcd-\xe5])(.)"
    matches = list(re.finditer(pattern, scm[start:start + section["size"]], re.S))
    require(len(matches) == 1, "Missing or ambiguous CREATE_PLAYER instruction")
    hit = matches[0]
    xyz = [struct.unpack("<f", axis)[0] for axis in hit.groups()[:3]]
    handle = ((hit[4][0] - 0xCD) << 8) | hit[5][0]
    return {"mission": task, "fileOffset": start + hit.start(), "position": xyz, "global": handle}


def canonical_txd(native):
    """Zero ambiguity in unused bytes of librw's opaque X8R8G8B8 output."""
    from vcs_model_assets import chunks
    txd = bytearray(native)
    for kind, p, end in chunks(native, 12, len(native)):
        if kind != 0x15:
            continue
        fmt, width, height, depth, mipmaps = struct.unpack_from("<IHHBB", native, p + 88)
        length = struct.unpack_from("<I", native, p + 100)[0]
        require((fmt, depth, mipmaps) == (22, 32, 1) and width*height*4 == length
                and p + 104 + length <= end, "Unexpected Vance texture layout")
        txd[p+107:p+104+length:4] = b"\xff" * (width * height)
    return bytes(txd)


def verify_ped(dff, txd, player=True):
    from vcs_model_assets import SA_PED_BONES, chunks, native_textures, vehicle_material_textures
    for kind, blob in ((0x10, dff), (0x16, txd)):
        require(struct.unpack_from("<III", blob) == (kind, len(blob) - 12, 0x1803ffff), "Invalid RW 3.6 file")
    textures = set(native_textures(txd))
    if player: require("ig_vance_trousers_camo" in textures and "ig_vance_head_new" in textures, "Unexpected outfit")
    require(vehicle_material_textures(dff) <= textures, "Unresolved player texture")
    for k, p, _ in chunks(txd, 12, len(txd)):
        if k == 0x15:
            require(struct.unpack_from("<I", txd, p + 12)[0] == 9, "Unsupported native texture format")
    counts = Counter()

    def walk(lo, hi, n=0):
        for k, p, e in chunks(dff, lo, hi):
            if k == 0x0f:
                n, = struct.unpack_from("<I", dff, p + 20)
                counts["vertices"] += n
            if k in (0x0e, 0x0f, 0x1a, 3):
                walk(p, e, n)
            elif k == 0x11e and struct.unpack_from("<I", dff, p + 8)[0]:
                entries = list(struct.iter_unpack("<iii", dff[p+20:e]))
                require(entries == [(tag, i, f) for i, (tag, f) in enumerate(SA_PED_BONES)],
                        "HAnim hierarchy differs from SA")
                counts["bones"] += len(entries)
            elif k == 0x116:
                bones, used, maximum = dff[p:p+3]
                require(n > 0 and bones == len(SA_PED_BONES) and 1 <= maximum <= 4, "Invalid skin")
                idx = p + 4 + used
                weights = idx + n * 4
                require(weights + n * 16 + bones * 64 + 12 == e, "Invalid inverse bind matrices")
                require(max(dff[p+4:weights]) < bones, "Bone index outside hierarchy")
                for row in struct.iter_unpack("<4f", dff[weights:weights+n*16]):
                    require(all(math.isfinite(v) for v in row) and abs(sum(row) - 1) < 0.02,
                            "Invalid vertex weights")
                counts["skinned"] += n
    walk(12, len(dff))
    require(counts["bones"] == len(SA_PED_BONES) and counts["skinned"] == counts["vertices"] > 0,
            "Player mesh lacks a valid SA skin")
    return {**counts, "textures": sorted(textures)}


def convert_player(game, disc, converter, out):
    from ps2 import u32
    from modelnames import model_hash
    from vcs_model_assets import adapt_pedestrian
    from vcs_traffic_animations import convert_locomotion
    info = game.model(0)
    raw = game.data
    require(info and raw[info + 16] == 7 and u32(raw, info + 8) == model_hash("plr"), "Missing model 0 PLR")
    palette = u32(raw, 0x90)
    slot, = struct.unpack_from("<h", raw, info + 30)
    require(slot >= 0, "Missing player texture slot")
    tx = u32(raw, game.stream + 8) + slot
    sources = {}
    with tempfile.TemporaryDirectory(prefix="player-", dir=out) as tmp:
        tmp = Path(tmp)
        (tmp / "game.dat").write_bytes(raw)
        with (disc / "GTA3PS2.IMG").open("rb") as handle:
            for index, ext, result, magic in ((0, "mdl", "dff", b"ldm\0"), (tx, "tex", "txd", b"xet\0")):
                blob = game.stream_asset(handle, index)
                require(blob.startswith(magic), f"Missing {ext} in streaming table")
                sources[ext] = {"index": index, "offset": handle.tell() - len(blob), "size": len(blob), "sha256": sha(blob)}
                (tmp / f"plr.{ext}").write_bytes(blob)
                task = subprocess.run([str(converter), "-v", "36003", "-g", "game.dat", f"plr.{ext}", f"plr.{result}"],
                                      cwd=tmp, capture_output=True, timeout=90)
                require(task.returncode == 0, f"vcsconv {ext} failed: {task.stderr.decode(errors='replace')}")
        dff = adapt_pedestrian((tmp / "plr.dff").read_bytes(), "plr", raw[info:info+0xfc], raw[palette:palette+720])
        txd = canonical_txd((tmp / "plr.txd").read_bytes())
    result = verify_ped(dff, txd)
    # The PS2 association table binds model 0 to movement group 30.
    # Retain its four slot names, not the MTA replacement names.
    clips, _ = convert_locomotion(raw, disc / "GTA3PS2.IMG", game.model_table, {0})
    require(clips[:4] == b"ANP3" and struct.unpack_from("<I", clips, 32)[0] == 4,
            "Expected four original movement clips")
    clips = clips[:8] + b"vcsvic".ljust(24, b"\0") + clips[32:]
    (out / "vcsvic.ifp").write_bytes(clips)
    (out / "victor.dff").write_bytes(dff)
    (out / "victor.txd").write_bytes(txd)
    return {"model": 0, "modelName": "plr", "source": sources, "validation": result,
            "locomotion": {"block": "vcsvic", "group": u32(raw, info + 0x30),
                           "clips": ["ped_walk_player", "ped_run_player", "ped_sprint_civi", "ped_idle_stance"]}}


def cache_signature(args, tools, disc, converter):
    """Pin conversion inputs and options, including the target's available model IDs."""
    deps = [Path(__file__), ROOT / "tools/Assets/disc.py", converter, tools[0] / "vcs_model_assets.py",
            tools[0] / "vcs_traffic_animations.py", tools[1] / "modelnames.py", tools[1] / "ps2.py"]
    signature = {"inputs": {key: DIGESTS[key] for key in disc.files},
                 "python": list(sys.version_info[:3])}
    if not args.player_only:
        from tools.Assets.player_world import available_ids
        from PIL import __version__ as pillow
        from tools.Assets.ide import name_inputs
        deps += name_inputs(tools[1])
        deps += [ROOT / "tools/Assets/ide.py", ROOT / "tools/Assets/player_world.py",
                 tools[1] / "references/librwgta/tools/storiesview/vcs_links.inc"]
        deps += sorted(tools[1].glob("*.py"))
        signature.update(radius=args.radius, zOffset=args.z_offset, pillow=pillow,
                         ideSlots=sha(str(list(available_ids(args.sa, args.first_id))).encode()))
    signature["tools"] = {str(f): sha(f.read_bytes()) for f in deps}
    return sha(json.dumps(signature, sort_keys=True).encode())


def cached(report, signature, outputs):
    if not report.is_file():
        return False
    try:
        record = json.loads(report.read_text(encoding="utf8"))
        return record["cacheKey"] == signature and all(
            sha((report.parent / file).read_bytes()) == record["sha256"][file] for file in outputs)
    except (OSError, KeyError, ValueError, TypeError):
        return False


def run(args):
    sys.dont_write_bytecode = True
    dev = args.dev_root.resolve(strict=True)
    tools = [dev / "MTA-VCS/tools", dev / "mta_map_tools"]
    sys.path[:0] = [str(p.resolve(strict=True)) for p in tools]
    from ps2 import GameData
    out = ROOT / "build/player"
    out.mkdir(parents=True, exist_ok=True)
    converter = out / "vcsconv.exe"
    if not converter.exists() or args.rebuild_converter:
        import build_vcs_model_converter
        build_vcs_model_converter.build(tools[1] / "references", args.compiler.resolve(strict=True), converter)
    disc = load_disc(args.iso, not args.player_only)
    report = out / ("player-only.json" if args.player_only else "player.json")
    outputs = ["victor.dff", "victor.txd", "vcsvic.ifp"]
    if not args.player_only:
        outputs += ["baxter." + ext for ext in ("img", "ide", "ipl", "col", "json")]
    signature = cache_signature(args, tools, disc, converter)
    if not args.force and cached(report, signature, outputs):
        print("Verified player cache:", report)
        return
    game = GameData(disc)
    spawn = spawn_record(disc.files["MAIN.SCM"])
    result = {"sources": {n: DIGESTS[n] for n in disc.files}, "spawn": spawn,
              "player": convert_player(game, disc, converter, out)}
    if not args.player_only:
        from tools.Assets.player_world import generate
        result["baxter"] = generate(game, disc, out, spawn["position"], args)
    result["cacheKey"] = signature
    result["sha256"] = {name: sha((out / name).read_bytes()) for name in outputs}
    with tempfile.NamedTemporaryFile(dir=out, mode="w", encoding="utf8", delete=False) as pending:
        json.dump(result, pending, indent=2)
        pending.write("\n")
    os.replace(pending.name, report)
    print(json.dumps(result, indent=2))


def cli():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--iso", type=Path, default=DEFAULT_ISO)
    parser.add_argument("--dev-root", type=Path, default=Path("D:/dev"))
    parser.add_argument("--compiler", type=Path, default=DEFAULT_COMPILER)
    parser.add_argument("--rebuild-converter", action="store_true")
    parser.add_argument("--force", action="store_true", help="Rebuild assets even if cached")
    parser.add_argument("--player-only", action="store_true")
    parser.add_argument("--sa", type=Path, default=Path("D:/Game/gtasa_clean"))
    parser.add_argument("--radius", type=float, default=320.0)
    parser.add_argument("--z-offset", type=float, default=0)
    parser.add_argument("--first-id", type=int, default=19000)
    run(parser.parse_args())


if __name__ == "__main__":
    cli()
