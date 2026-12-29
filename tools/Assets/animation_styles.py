"""Read association groups, action slots and flags from the PS2 animation manager."""
from dataclasses import dataclass
import struct


@dataclass(frozen=True)
class Association:
    group: int
    action: int
    flags: int
    name: str
    style: str
    block: str
    clip: str
    ordinal: int

    def row(self):
        return (f"{self.group}\t{self.action}\t{self.flags}\t{self.name}\t"
                f"{self.style}\t{self.block}\t{self.clip}\t{self.ordinal}\n")


def text(value):
    name = value.partition(b"\0")[0].decode("ascii")
    if not name or any(c.isspace() for c in name):
        raise ValueError(f"Invalid PS2 animation name {name!r}")
    return name


def associations(raw):
    """The same numeric action can select different clips in different groups."""
    group = struct.Struct("<24s20sII")
    entry = struct.Struct("<I44s4xI")
    manager, = struct.unpack_from("<I", raw, 0x80)
    table = manager + 200 * group.size
    groups, entries, actions = struct.unpack_from("<III", raw, table + 990 * entry.size)
    if not (0 < groups <= 200 and 0 < actions <= entries <= 990):
        raise ValueError("Invalid PS2 animation manager counts")
    result, seen, keys = [], set(), set()
    for index in range(groups):
        style, block, first, count = group.unpack_from(raw, manager + index * group.size)
        if not count or first != len(result) or first + count > entries:
            raise ValueError(f"Invalid PS2 animation range for group {index}")
        for ordinal in range(first, first + count):
            action, name, flags = entry.unpack_from(raw, table + ordinal * entry.size)
            if action >= actions or (index, action) in keys:
                raise ValueError(f"Invalid or duplicate animation {index}/{action}")
            # Keep the legacy name for the first definition of each action.
            clip = f"v{action}" if action not in seen else f"v{action}g{index}"
            result.append(Association(index, action, flags, text(name).lower(),
                                      text(style), text(block), clip, ordinal))
            keys.add((index, action))
            seen.add(action)
    if len(result) != entries or len(seen) != actions:
        raise ValueError("Incomplete PS2 animation table")
    return result
