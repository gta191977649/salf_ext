"""Audit the instrumented city/coast sweep and optional PCSX2 RAM comparison."""
import argparse
import hashlib
import json
import math
import struct
from collections import Counter, defaultdict
from statistics import median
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
    nodes = list(struct.iter_unpack("<hhbBHH", tables[b"NODE"]))
    links = struct.unpack("<17652H", tables[b"LINK"])
    index = struct.unpack("<6354H", tables[b"LIDX"])
    lanes = list(struct.iter_unpack("<HH", tables[b"LANE"]))
    gang_models = {}
    for line in lines:
        if line.startswith("TRAFFIC_GANG "):
            record = fields(line)
            gang_models[int(record["type"])] = set(map(int, record["models"].split(",")))
    check(set(gang_models) == set(range(7, 16)), "Missing script gang assignments")
    sectors = defaultdict(list)
    for i, (x, y, _, _, first, flags) in enumerate(nodes):
        if i < 3079 and not any(lanes[index[j]][1] & 63 for j in range(first, first + (flags & 15))):
            continue
        sectors[(y + 24000) // 6000 * 8 + (x + 24000) // 6000].append(i)

    closed = None
    if observation:
        ps2 = json.loads(observation.read_text("utf-8"))
        check(ps2["elf_sha256"] == EXE and ps2["main_scm_sha256"] == EXPECTED and
              ps2["completed"] and ps2["exited"] and ps2["clock_advanced"], "No live US game clock")
        check(all(not table["changed_indices"] for table in ps2["initial"]["tables"].values()),
              "Cold PS2 tables differ from disc")
        final = ps2["final"]
        expected = dict(closures=final["closures_sha256"], population=final["tables"]["population"]["sha256"])
        check(probe == expected, "Unmatched runtime state. Compare the same world phase.")
        closed = bytearray(bool(n[-1] & 32) for n in nodes)
        for i, old, flags in final["changed_flags"]:
            check(nodes[i][-1] == old, f"Different PS2 initial flags at node {i}")
            closed[i] = bool(flags & 32)
        check(hashlib.sha256(closed).hexdigest() == probe["closures"], "Incomplete reference closures")
        print("PS2 matched closures and population,", sum(closed), "closed nodes")

    def lookup(address):
        area, local = map(int, address.split(","))
        check(0 <= area < 64 and 0 <= local < len(sectors[area]), f"Invalid native address {address}")
        return sectors[area][local]

    def road(a, b):
        first, flags = nodes[a][-2:]
        slot = next((j for j in range(first, first + (flags & 15)) if (links[j] & 16383) == b), None)
        check(slot is not None and slot < len(index), f"Invalid native edge {a} to {b}")
        anchor, value = lanes[index[slot]]
        shift = 3 if anchor & 16383 == a else 0
        return (value >> shift) & 7, (value >> (3 - shift)) & 7

    mounted = next(fields(line) for line in lines if line.startswith("SA_PATHS "))
    check((mounted["sectors"], mounted["links"], mounted["navigation"], mounted["laneWidth"]) ==
          ("64", "17584", "3143", "5"), "Unexpected SA sectors")
    resident = sum(map(len, sectors.values()))
    check(resident == 8352 and int(mounted["nodes"]) == resident and int(mounted["sourceNodes"]) == len(nodes),
          "Wrong source or native node count")
    section = site = None
    turns = set()
    samples, moves, routes, groups, gangs = {}, set(), defaultdict(set), set(), set()
    counts, lane_errors = Counter(), []
    cleanup = None
    for line in lines:
        if line.startswith("TRAFFIC_TEST node="):
            section = int(fields(line)["boatOverride"])
            site = int(fields(line)["node"])
        elif line.startswith("TRAFFIC_TEST end "):
            cleanup = fields(line)
        elif line.startswith("TRAFFIC ms="):
            values = fields(line)
            check(values["native"] == "1" and int(values["nodes"]) == resident, "Lost a mounted SA sector")
            groups.add(int(values["group"]))
        elif line.startswith("TRAFFIC_SAMPLE "):
            data = fields(line)
            kind = line.split()[1]
            model = int(data["vcs"])
            if kind == "boat":
                check(model in boats and section == 1, "Unexpected boat model or phase")
            key = (site, kind, model, int(data["h"]))
            p = tuple(map(float, data["pos"].split(",")))
            check(all(map(math.isfinite, p)), "Non-finite position")
            if math.dist(samples.setdefault(key, p), p) > 1.0:
                moves.add((section, kind))
            counts[kind] += 1
            if kind == "ped" and 7 <= int(data["type"]) <= 15:
                check(0 < model < 170 and model in gang_models[int(data["type"])],
                      f"Wrong script gang role for model {model}")
                gangs.add((model, int(data["type"])))
            if kind != "car" or int(data["mission"]) != 1:
                continue
            a, b = lookup(data["from"]), lookup(data["to"])
            if closed is not None:
                check(not closed[a] and not closed[b], f"Closed cruise link {a} to {b}")
                first, flags = nodes[a][-2:]
                if any(closed[links[j] & 16383] for j in range(first, first + (flags & 15))):
                    counts["nearClosure"] += 1
            outgoing, opposite = road(a, b)
            lane = int(data["lane"])
            check(outgoing == int(data["lanes"]) and 0 <= lane < outgoing,
                  f"Forbidden direction or lane {a} to {b} lane {lane}/{outgoing}")
            check(int(data["sign"]) == (-1 if tuple(map(int, data["from"].split(","))) <
                                         tuple(map(int, data["to"].split(","))) else 1), "Wrong SA travel sign")
            routes[key].add(int(data["link"]))
            counts["cruise"] += 1
            # Only compare offsets on straight, constant-width stretches.
            # The SA target is the upcoming link, so a bend can be far away.
            if data["prev"].startswith("65535,"):
                continue
            prev = lookup(data["prev"])
            x, y, _, w, *_ = nodes[a]
            u, v = (nodes[b][0] - x) / 8, (nodes[b][1] - y) / 8
            r, s = (x - nodes[prev][0]) / 8, (y - nodes[prev][1]) / 8
            length, before = math.hypot(u, v), math.hypot(r, s)
            incoming = road(prev, a)
            check(incoming[0], f"Forbidden approach {prev} to {a}")
            angle = math.degrees(math.atan2(r * v - s * u, r * u + s * v))
            if 45 <= abs(angle) <= 135:
                turns.add((prev, a, b, "left" if angle > 0 else "right"))
            if not before or (u * r + v * s) < .998 * length * before or w != nodes[b][3] or w != nodes[prev][3]:
                continue
            if incoming != (outgoing, opposite):
                continue
            dx, dy = p[0] - x / 8, p[1] - y / 8
            along = (dx*u + dy*v) / length
            if not -before / 2 <= along <= length / 2:
                continue
            offset = (dx*v - dy*u) / length
            expected = (2.5 + w / 16 if opposite else (1 - outgoing) * 2.5) + lane * 5
            lane_errors.append(abs(offset - expected))
    check(cleanup and cleanup["active"] == "0", "Native traffic not suspended")
    check(len(groups) > 1 and any(len(links) > 1 for links in routes.values()), "No group or route changes")
    check({(0, "ped"), (0, "car")} <= moves, "Missing measured city displacement")
    print("Samples", dict(counts), "groups", sorted(groups), "gang models and roles", sorted(gangs))
    print("Distinct turn choices", dict(Counter(turn[-1] for turn in turns)))
    print("Movement", sorted(moves), "cleanup", cleanup)
    if lane_errors:
        print(f"Straight segments n={len(lane_errors)} median absolute error={median(lane_errors):.3f} m "
              f"maximum={max(lane_errors):.3f} m")
        check(median(lane_errors) < 1, "Systematic lateral displacement")
    check(lane_errors, "No straight lane samples")
    check(turns, "No sampled junction turns")
    check((1, "boat") in moves, "No measured boat displacement")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("--observation", type=Path)
    args = parser.parse_args()
    verify(args.log, args.observation)


if __name__ == "__main__":
    main()
