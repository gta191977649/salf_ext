"""Compare the in-game -IdeTest probe with the installed map and source time model inventory."""
import argparse
import csv
import json
import re
import struct
from collections import Counter
from pathlib import Path

from tools.Assets.city import GameData, cv
from tools.Assets.disc import Disc, ISO, ROOT, check, sha, u32
from tools.Assets.player_assets import DIGESTS, DiscFile
from tools.Assets.ide import ModelDefinitions
from tools.Assets.script_assets import SPECIAL_PICKUPS, model_name_key

BUILD = ROOT / "build"
PACK = BUILD / "sandbox/update/gtavcs"
OUTPUT = BUILD / "ide-regression"


def load_json(path):
    return json.loads((BUILD / path).read_text(encoding="utf8"))


def active_definitions(models, game):
    """Resolve renamed city meshes and relocated script slots through the live load list."""
    host = PACK.parents[1]
    lines = (PACK / "data/gta.dat").read_text("ascii").splitlines()
    roles = {row[1]: host / row[2] for line in lines if len(row := line.split()) == 3 and
             row[0] == "#STORIES" and row[1] in ("MODEL_BINDINGS", "OBJECTS")}
    files = [host / line[4:] for line in lines if line.startswith("IDE ") and
             Path(line[4:]).name.lower() in ("world.ide", "baxter.ide")]
    check(len(files) == 2 and len(roles) == 2, "missing active IDE or model table")
    original = {m["name"]: m for m in models}
    bindings = {}
    for line in roles["MODEL_BINDINGS"].read_text("ascii").splitlines():
        _, source, slot, old, active, *_ = line.split()
        if old not in original and active in original:
            old = active
        check(original[old]["sourceId"] == int(source), f"unexpected city mesh {old}")
        bindings[old] = int(slot), active
    metadata = ModelDefinitions(game, cv)
    for line in roles["OBJECTS"].read_text("ascii").splitlines():
        label, slot, source = line.split()
        name = "vco" + source
        if name not in original and label in SPECIAL_PICKUPS:
            # An upgraded package can contain pickups absent from the earlier build inventory.
            check(u32(game.data, game.model(int(source)) + 8) == model_name_key(label), f"bad pickup {name}")
            info = metadata.read(int(source), {"flags": "disable_backface_culling"}, "high")
            original[name] = dict(id=int(slot), name=name, **info)
        check(original[name]["sourceId"] == int(source), f"unexpected script mesh {name}")
        bindings[name] = int(slot), name
    active_models = {}
    for name, model in original.items():
        slot, alias = bindings.get(name, (model["id"], name))
        check(slot not in active_models, f"duplicate active slot {slot}")
        active_models[slot] = dict(model, name=alias, id=slot)
    return files, active_models


def audit(log):
    text = log.read_text(encoding="utf8", errors="replace")
    check(not re.search(r"^(ASSERT|HALT|FAILED|FROZEN|IDE_DIFF|UNBOUND)\b", text, re.M), "in-game IDE check failed")
    records = re.findall(r"^IDE_TEST (.*)$", text, re.M)
    check(len(records) == 2 and records[-1].startswith("complete "), "incomplete -IdeTest trace")
    result = {key: int(value) for key, value in re.findall(r"(\w+)=(\d+)", " ".join(records))}
    check(result["culled"] == result["mismatches"] == 0, "runtime model or entity flag mismatch")
    rows = load_json("city/placements.json")
    check(len(rows) == result["buildings"] + result["dummies"], "incomplete IPL coverage")
    models = list(load_json("city/world.json")["models"].values())
    models += load_json("player/baxter.json")["models"] + load_json("script_assets/definitions.json")
    data = Disc(ISO).file("PS2/GAME.DTZ")
    check(sha(data) == DIGESTS["PS2/GAME.DTZ"], "unexpected GAME.DTZ")
    game = GameData(DiscFile({"PS2/GAME.DTZ": data}))
    files, by_slot = active_definitions(models, game)
    mounted = {}
    for file in files:
        for line in file.read_text("ascii").splitlines():
            if "," not in line:
                continue
            slot, name, txd, distance, flags, *hours = line.split(", ")
            slot = int(slot)
            check(slot not in mounted and int(flags) & 0x200000, f"bad slot or backface flag {slot}")
            mounted[slot] = (name, txd, distance, int(flags), list(map(int, hours)))
    check(by_slot.keys() <= mounted.keys(), "missing active source definitions")
    check(len(mounted) == result["definitions"], "incomplete native definitions")
    check(sum(bool(m[-1]) for m in mounted.values()) == result["timed"], "time model count")
    check(sum(bool(m[3] & 8192) for m in mounted.values()) == result["trees"], "tree count")
    check(sum(bool(m[3] & 16384) for m in mounted.values()) == result["palms"], "palm count")
    frames = {}
    for frame, hour, active in re.findall(r"^IDE_FRAME frame=(\d+) hour=(\d+) active=([\d,]+)$", text, re.M):
        frames[int(frame)] = int(hour), set(map(int, active.rstrip(",").split(",")))
    check(len(frames) == result["frames"] == 13, "incomplete view sweep")
    slots = {r["model"]: r["slot"] for r in rows if not r["dim"]}
    for i, source in enumerate([545, 545, 540, 540]):
        check(slots[source] in frames[670000 + i][1], f"missing foliage in view {i}")
    for frame, expected in enumerate([18, 19, 0, 5, 8, 23, 12, 21, 12], 670004):
        hour, active = frames[frame]
        check(hour == expected, f"unexpected game hour in view {frame}")
        for source in ([3014, 3026] if frame < 670011 else [4851]):
            slot = slots[source]
            start, stop = mounted[slot][-1]
            visible = start <= hour < stop if start < stop else hour >= start or hour < stop
            check((slot in active) == visible, f"unexpected RwObject state for {source} at {hour}")

    names = cv.NameSources(game, cv.JSRW_TABLE, cv.LINKS.parent.parent / "storiesconv")
    timed = {i for i in range(game.model_count) if game.model(i) and game.data[game.model(i) + 16] == 3}
    links = {i for _, i in cv.linked_models(game).values()}
    entity_count = Counter(i for _, i, _, _ in game.entities())
    unmatched = sorted(timed - {m["sourceId"] for m in models})
    counts = Counter(r["slot"] for r in rows)
    OUTPUT.mkdir(exist_ok=True)
    with (OUTPUT / "ide-audit.csv").open("w", encoding="utf-8-sig", newline="") as out:
        writer = csv.writer(out)
        writer.writerow(["SA slot", "SA name", "PS2 ID", "PS2 name", "Source flags", "SA IDE flags",
                         "Tier", "Distance", "On", "Off", "Placements"])
        for slot, (name, txd, distance, flags, hours) in sorted(mounted.items()):
            m = by_slot.get(slot)
            values = ["", "", "", "cutscene"]
            check(m or name.startswith("office"), f"unexpected model {name}")
            if m:
                source = m["sourceId"]
                addr = game.model(source)
                raw, = struct.unpack_from("<H", game.data, addr + 58)
                check((name, flags, hours) == (m["name"], m["flags"], m["hours"] or []), f"bad model {slot}")
                if source in timed:
                    check(tuple(hours) == struct.unpack_from("<ii", game.data, addr + 64), f"hours for {source}")
                values = [source, m["sourceName"], hex(raw), m["mode"]]
            writer.writerow([slot, name, *values[:3], hex(flags), values[3], distance, *(hours or ["", ""]), counts[slot]])
    with (OUTPUT / "unbound-time-models.csv").open("w", encoding="utf-8-sig", newline="") as out:
        writer = csv.writer(out)
        writer.writerow(["PS2 ID", "Name", "On", "Off", "Other model", "Entities", "Level link", "Stream sectors"])
        for i in unmatched:
            times = struct.unpack_from("<iih", game.data, game.model(i) + 64)
            sectors = u32(game.data, game.streaming_table + 24 * i + 20)
            writer.writerow([i, names.model(i)[0], *times, entity_count[i], i in links, sectors])
            check(i not in links and not sectors, f"available time model {i} was skipped")
    result.update(ps2TimeModels=len(timed), unbound=unmatched, linked=sum(r["lod"] != -1 for r in rows),
                  timedLinks=sum(bool(r["hours"]) and r["lod"] != -1 for r in rows))
    (OUTPUT / "result.json").write_text(json.dumps(result, indent=2) + "\n")
    print(json.dumps(result))


if __name__ == "__main__":
    cli = argparse.ArgumentParser()
    cli.add_argument("log", type=Path, nargs="?", default=BUILD / "runtime.log")
    audit(cli.parse_args().log)
