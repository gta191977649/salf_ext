"""Rebuild PS2 movements and gestures in memory, then compare against the active DLC."""
from pathlib import Path
import argparse
import struct
import tempfile

from tools.Assets import cast, roster
from tools.Assets.disc import check
from tools.Build import sandbox

DLC = sandbox.LAB / "update/gtavcs"
BANK = DLC / "models/baxter.img"


def stream_ifp(member):
    with BANK.open("rb") as archive:
        version, count = struct.unpack("<4sI", archive.read(8))
        check(version == b"VER2" and count < 65536, "bad IMG directory")
        index = archive.read(count * 32)
        for sector, size, _, raw in struct.iter_unpack("<IHH24s", index):
            if raw.rstrip(b"\0") != member:
                continue
            archive.seek(sector * 2048)
            data = archive.read(size * 2048)
            check(data[:4] == b"ANP3", "not an SA animation bank")
            length = struct.unpack_from("<I", data, 4)[0] + 8
            check(36 <= length <= len(data), "truncated animation bank")
            return data[:length]
    raise KeyError(member)


def verify(iso):
    disc = cast.load_disc(iso, False)
    game = cast.GameData(disc)
    peds = []
    with (disc / "GTA3PS2.IMG").open("rb") as archive:
        for model in range(game.model_count):
            offset = game.model(model)
            if offset and game.data[offset + 16] == 7 and game.stream_asset(archive, model):
                peds.append(model)
    moves, _ = roster.convert_locomotion(game.data, disc / "GTA3PS2.IMG", game.model_table, peds)
    replacements = {name.removeprefix("ped_"): raw[24:] for name, raw in roster.anim_records(moves)}
    original = list(roster.anim_records((sandbox.SOURCE / "anim/ped.ifp").read_bytes()))
    installed = list(roster.anim_records((DLC / "anim/ped.ifp").read_bytes()))
    check(len(installed) == len(original), "SA slot count changed")
    used = set()
    for (key, base), (name, clip) in zip(original, installed):
        check(key == name, f"index mismatch on {key}")
        check(clip[24:] == replacements.get(key, base[24:]), f"motion data mismatch on {key}")
        if key in replacements:
            used.add(key)
    print(f"PED.IFP {len(installed)} slots, {len(used)} PS2 matches, {len(installed)-len(used)} SA originals")
    print("Unused movements:", ", ".join(sorted(replacements.keys() - used)))
    with tempfile.TemporaryDirectory(dir=sandbox.BUILD, prefix="ifp-") as scratch:
        work = Path(scratch)
        cast.gestures(disc, game.data, work)
        gestures = stream_ifp(b"vcposes.ifp")
        check((work / "vcposes.ifp").read_bytes() == gestures, "PS2 gestures differ")
        check((work / "vcposes.tsv").read_text() == (DLC / "data/vcposes.tsv").read_text(), "pose IDs differ")
        print("VCPOSES matches PS2 conversion:", len(list(roster.anim_records(gestures))))
        scene = sandbox.BUILD / "cinematics/jera1"
        office = sandbox.office_tracks(scene, sandbox.OFFICE_MODELS, work)
        # The disc lists Jerry first. The development reference sorts by slot.
        installed_office = stream_ifp(b"vcoffice.ifp")
        check(office[:36] == installed_office[:36] and
              sorted(roster.anim_records(office)) == sorted(roster.anim_records(installed_office)),
              "office tracks differ from converted JERA1")
        print("VCOFFICE matches converted JERA1 cache:", len(list(roster.anim_records(office))))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--iso", type=Path, default=cast.DEFAULT_ISO)
    verify(parser.parse_args().iso)

