"""Translate US GAME.DTZ simple/time models to SA atomic IDE definitions."""
import math
import re
import struct

from tools.Assets.disc import check

# CSimpleModelInfo::flags is a packed runtime word, not a PC IDE field.
# Low bits 0 and 1 select a damaged atomic. Bit 4 is the big-building flag.
# The legacy no-fade, subway, unlit and distance bits have no SA atomic
# renderer equivalent. Preserve them in the audit, not as unrelated SA bits.
BIG_BUILDING = 0x10
DRAW_LAST = 0x4
TREE = 0x2000
PALM = 0x4000
GARAGE_DOOR = 0x800
TWO_SIDED = 0x200000
RENDER_FLAGS = (
    (0x0004, 0x0001),   # wet road
    (0x0040, DRAW_LAST),
    (0x0080, 0x0008),   # additive
    (0x0400, 0x0040),   # no Z write
    (0x0800, 0x0080),   # no shadows
    (0x2000, 0x0200),   # glass 1
    (0x4000, 0x0400),   # glass 2
)


def flags_for_sa(raw, labels, name=""):
    flags = sum(target for mask, target in RENDER_FLAGS if raw & mask)
    if "draw_last" in labels:
        flags |= DRAW_LAST
    if "disable_backface_culling" in labels:
        flags |= TWO_SIDED
    # SA's special type moves the whole instance in the wind. Do not sway
    # buildings, distant foliage cards, or multi-tree batches as one trunk.
    if not raw & (BIG_BUILDING | 0x6000):
        if re.fullmatch(r"veg_pal(?:m|wee)[a-z0-9]*|[a-z]+_offpalm", name):
            flags |= PALM
        elif re.fullmatch(r"veg_tree[a-z0-9]*|[a-z]+_tree\d+_\d+", name):
            flags |= TREE
    return flags


def name_inputs(tools):
    """Files consulted by NameSources when verifying the original model hashes."""
    from modelnames import JSRW_TABLE
    base = tools / "references/librwgta/tools/storiesconv"
    return [JSRW_TABLE, base / "vcs_hashes.inc", base / "hashes.inc"]


class ModelDefinitions:
    def __init__(self, game, converter):
        self.game = game
        # Only accept names matching the original uppercase model key.
        self.names = getattr(converter, 'disc_names', None)
        if self.names is None:
            self.names = converter.NameSources(game, converter.JSRW_TABLE, converter.LINKS.parent.parent / "storiesconv")

    def read(self, model, attrs, mode):
        data = self.game.data
        offset = self.game.model(model)
        check(offset and data[offset + 16] in (1, 3), f"not a map atomic {model}")
        raw, = struct.unpack_from("<H", data, offset + 58)
        name = (self.names.model(model)[0] or "").lower()
        hours = None
        other = -1
        if data[offset + 16] == 3:
            start, stop, other = struct.unpack_from("<iih", data, offset + 64)
            hours = [start, stop]
        if "timeIn" in attrs:
            # A resident level instance can carry an explicit visibility window.
            hours = [int(attrs["timeIn"]), int(attrs["timeOut"])]
        if hours:
            check(all(0 <= h <= 24 for h in hours), f"invalid time range {model}")
        labels = set(attrs["flags"].split(","))
        if mode == "high" and raw & BIG_BUILDING:
            mode = "lod"
        return dict(sourceId=model, sourceName=name, rawFlags=raw,
                    flags=flags_for_sa(raw, labels, name), mode=mode, hours=hours,
                    otherTimeModel=other, drawLastPass="draw_last" in labels and not raw & 0x40)


def bind_garage_doors(scan, rows, models):
    """Match original SET_GARAGE footprints to the resident door placements."""
    # A PS2 door can share the inert profile with vegetation. Match its
    # placement to an entrance plane before choosing the SA entity class.
    eligible = [p for p in rows if p['tier'] == 'high' and not p['dim']
                and p['objectData'] >= 0 and p['properties'][0] >= 99999]
    doors = set()
    for line in scan.splitlines():
        if b' op=0145 ' not in line or not line.startswith(b'MAIN '):
            continue
        args = line.split()[4:]
        check(len(args) == 10, 'Invalid SET_GARAGE parameters')
        x, y, z, ax, ay, bx, by, top = map(float, args[:8])
        corners = [(x, y), (ax, ay), (ax + bx - x, ay + by - y), (bx, by)]
        centers = [((a + c) / 2, (b + d) / 2, (z + top) / 2)
                   for (a, b), (c, d) in zip(corners, corners[1:] + corners[:1])]
        candidates = [p for p in eligible if any(math.dist(p['position'], c) < 1.5 for c in centers)]
        check(len(candidates) == 1, 'Missing or ambiguous garage door at ' + str((x, y, z)))
        door = candidates[0]
        check(door['name'] in models and not models[door['name']]['flags'] & (TREE | PALM | 0x600),
              'Incompatible garage door model')
        doors.add(door['name'])
    check(doors, 'Missing garage definitions')
    for name in doors:
        models[name]['flags'] |= GARAGE_DOOR
    for p in rows:
        if p['name'] in doors:
            p['garageDoor'] = True


def definitions(models):
    lines = []
    for section, timed in (("objs", False), ("tobj", True)):
        records = [m for m in models if bool(m["hours"]) == timed]
        if not records:
            continue
        lines.append(section)
        for m in records:
            distance = m["drawDistance"]
            check(4 <= distance < 10000, f"invalid draw distance for {m['name']}")
            fields = [m["id"], m["name"], m["txd"], f"{distance:.2f}", m["flags"], *(m["hours"] or [])]
            lines.append(", ".join(map(str, fields)))
        lines.append("end")
    return "\n".join(lines) + "\n"
