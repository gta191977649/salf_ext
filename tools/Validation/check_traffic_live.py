"""Audit the instrumented city/coast sweep and optional PCSX2 RAM comparison."""
import argparse
import hashlib
import json
import math
import struct
from pathlib import Path

from tools.Assets.disc import EXPECTED, EXE, ROOT, check
from tools.Validation.check_traffic import FILE


def fields(line):
    return dict(item.split("=", 1) for item in line.split() if "=" in item)


def verify(log, observation=None):
    lines = log.read_text("utf-8", errors="replace").splitlines()
    check(not any(line.startswith(("HALT", "FATAL")) for line in lines), "Runtime error")
    build = next(fields(line) for line in lines if line.startswith("BUILD asi="))
    check(build["scm"] == EXPECTED, "Wrong SCM")
    current = hashlib.sha256((ROOT / "build/SALF.STORIES.asi").read_bytes()).hexdigest()
    print("ASI", build["asi"], "current" if current == build["asi"] else "historical")
    probe = next(fields(line) for line in lines if line.startswith("TRAFFIC_PS2 "))
    # Early samples labelled every vehicle as a car. Classify the recorded
    # traffic group from the installed file and check the live model IDs.
    blob = (ROOT / "build/sandbox/update/gtavcs" / FILE).read_bytes()
    cursor = 16
    tables = {}
    while cursor < len(blob) - 64:
        name, size = struct.unpack_from("<4sI", blob, cursor)
        cursor += 8
        tables[name] = blob[cursor:cursor + size]
        cursor += size
    groups = struct.unpack("<325i", tables[b"CARS"])
    sizes = struct.unpack("<13I", tables[b"SIZE"])
    boats = {groups[i * 25 + slot] for i in range(9, 13) for slot in range(sizes[i])}
    section = None
    samples, moves = {}, set()
    summary = {}
    cleanup = None
    for line in lines:
        if line.startswith("TRAFFIC_TEST node="):
            section = int(fields(line)["boatOverride"])
        elif line.startswith("TRAFFIC_TEST end "):
            cleanup = fields(line)
        elif line.startswith("TRAFFIC ms="):
            values = fields(line)
            check(int(values["failures"]) == 0, "Traffic model or allocation failure")
            check(int(values["walkers"]) <= 25 and int(values["vehicles"]) <= 16, "Population cap exceeded")
            summary[section] = values
        elif line.startswith("TRAFFIC_SAMPLE "):
            data = fields(line)
            kind = line.split()[1]
            model = int(data["vcs"])
            if kind == "car" and model in boats:
                kind = "boat"
            if kind == "boat":
                check(model in boats and section == 1, "Unexpected boat model or phase")
            key = (section, kind, model, int(data["h"]))
            p = tuple(map(float, data["pos"].split(",")))
            check(all(map(math.isfinite, p)), "Non-finite position")
            if math.dist(samples.setdefault(key, p), p) > 1.0:
                moves.add((section, kind))
    check(cleanup and cleanup["walkers"] == cleanup["vehicles"] == "0", "Incomplete cleanup")
    check(set(summary) == {0, 1}, "Missing traffic sweep section")
    city, coast = summary[0], summary[1]
    check(int(city["walkLinks"]) > 0 and int(city["driveLinks"]) > 0, "No link traversal in city")
    check({(0, "ped"), (0, "car")} <= moves, "Missing measured city displacement")
    check(int(coast["boats"]) > int(city["boats"]), "No boat spawned")
    check((1, "boat") in moves, "No measured boat displacement")
    print("City", city)
    print("Coast, test override", coast)
    print("Cleanup", cleanup)
    if observation:
        ps2 = json.loads(observation.read_text("utf-8"))
        check(ps2["elf_sha256"] == EXE and ps2["main_scm_sha256"] == EXPECTED and
              ps2["completed"] and ps2["exited"] and ps2["clock_advanced"], "No live US game clock")
        check(all(not table["changed_indices"] for table in ps2["initial"]["tables"].values()),
              "Cold PS2 tables differ from disc")
        final = ps2["final"]
        expected = dict(closures=final["closures_sha256"], population=final["tables"]["population"]["sha256"])
        for name in expected:
            print(name, "matched" if expected[name] == probe[name] else "different", expected[name], probe[name])
        check(probe == expected, "Unmatched runtime state. Compare the same world phase.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("--observation", type=Path)
    args = parser.parse_args()
    verify(args.log, args.observation)


if __name__ == "__main__":
    main()
