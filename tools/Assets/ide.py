"""Translate US GAME.DTZ simple/time models to SA atomic IDE definitions."""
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
