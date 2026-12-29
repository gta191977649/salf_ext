"""Read the SLUS-21423 PS2 resource image without modifying the source."""
from collections import Counter
from dataclasses import dataclass
import struct
import zlib

from tools.Assets.disc import Disc, check, sha, u32

IMAGE = 'Grand Theft Auto - Liberty City Stories (USA).iso'
BOOT = '65bc2ec3d8a1b9f8482fb7e69427f2539e7e7b49d9dd262bf31aa8aa54ec53b2'
SCRIPT = '2ab65c950b86f02078b56fbac10724c0bf90eb2329bddc7a480c98cc8a7a65d4'
DTZ = 'a9883c45f9d829c1828f34876fe9b197648466f0155528abaa050700da001f4d'
ARCHIVE_HASH = '6bf0283cde4cff148e498c9d5856a413498e4e694563987c77518cb93a7dad36'
LEVELS = ('indust', 'commer', 'suburb', 'underg')
# g3DTZ source/core/Streaming.h, PS2 LCS. Capacities include unused slots.
TABLES = (('mdl', 4900, b'ldm\0'), ('tex', 1200, b'xet\0'),
          ('col', 15, b'2loc'), ('anim', 60, b'mina'))


def fields(data, offset, fmt):
    layout = struct.Struct('<' + fmt)
    check(0 <= offset <= len(data) - layout.size, f'Invalid record at {offset:#x}')
    return layout.unpack_from(data, offset)


def name(raw):
    value = raw.split(b'\0', 1)[0].decode('ascii')
    check(value.isprintable() and not any(c in value for c in '/\\:'), 'Invalid disc name')
    return value


def inflate(raw, magic, limit):
    codec = zlib.decompressobj()
    data = codec.decompress(raw, limit + 1)
    check(codec.eof and not codec.unused_data and 32 <= len(data) <= limit and
          data[:4] == magic and u32(data, 8) == len(data), 'Invalid compressed PS2 image')
    return data


@dataclass(frozen=True)
class Entry:
    kind: str
    slot: int
    label: str
    sector: int
    sectors: int

    def read(self, archive):
        return archive[self.sector * 2048:(self.sector + self.sectors) * 2048]


def directory(game, archive):
    check(len(archive) % 2048 == 0, 'Unaligned GTA3PS2.IMG')
    start = u32(game, 0x7c)
    check(32 <= start < len(game), 'Invalid streaming pointer')
    at = start + 4
    entries = []
    for kind, count, magic in TABLES:
        for slot in range(count):
            sector, size = fields(game, at + 12, '2I')
            at += 20
            if size:
                check(archive[sector*2048:sector*2048+4] == magic, f'Invalid {kind} {slot}')
                entries.append(Entry(kind, slot, '', sector, size))
    table, capacity, count = fields(game, u32(game, at + 0xb8), '3I')
    check(count <= capacity <= 1000 and table + 32*count <= len(game), 'Invalid extra directory')
    for slot in range(count):
        sector, size, raw = fields(game, table + slot*32, 'II24s')
        label = name(raw)
        check(label and archive[sector*2048:sector*2048+4] == b'ldm\0', 'Invalid extra model')
        entries.append(Entry('extra', slot, label, sector, size))
    previous = None
    end = 0
    for entry in sorted(entries, key=lambda item: item.sector):
        # The extra directory can name an indexed model. Partial overlaps are invalid.
        alias = (previous and previous.kind == 'mdl' and entry.kind == 'extra' and
                 (previous.sector, previous.sectors) == (entry.sector, entry.sectors))
        check(entry.sector == end or alias, f'Gap or overlap at sector {entry.sector}')
        end = entry.sector + entry.sectors
        check(entry.sectors and end <= len(archive)//2048, 'Stream outside archive')
        data = entry.read(archive)
        size, body, reloc, pointers = fields(data, 8, '4I')
        check(32 <= body <= size <= len(data) and size > len(data)-2048 and
              reloc <= size and pointers <= (size-reloc)//4, f'Invalid stream header {entry}')
        previous = entry
    check(end * 2048 == len(archive), 'Unaccounted disc sectors')
    return entries


class LcsDisc(Disc):
    def __init__(self, image):
        super().__init__(image)
        check(self.size == 4010016768 and b'SLUS_214.23' in self.small('SYSTEM.CNF', 4096)
              and sha(self.small('SLUS_214.23')) == BOOT, 'Expected LCS SLUS-21423 US PS2 ISO')
        self.script = self.small('DATA/MAIN.SCM')
        check(sha(self.script) == SCRIPT, 'Unexpected LCS MAIN.SCM')
        packed = self.small('CHK/PS2/GAME.DTZ')
        check(sha(packed) == DTZ, 'Unexpected LCS GAME.DTZ')
        self.game = inflate(packed, b'GATG', 6001016)
        self.archive = self.small('MODELS/GTA3PS2.IMG', 46663680)
        check(sha(self.archive) == ARCHIVE_HASH, 'Unexpected LCS GTA3PS2.IMG')
        self.entries = directory(self.game, self.archive)
        self.lookup = {(e.kind, e.slot): e for e in self.entries}
        self.counts = dict(Counter(e.kind for e in self.entries))
        count, table = fields(self.game, 56, '2I')
        self.models = fields(self.game, table, f'{count}I')
        self.textures, _, self.texture_count = fields(self.game, u32(self.game, 96), '3I')

    def small(self, path, limit=16 << 20):
        start, length = self.locate(path)
        check(0 < length <= limit, 'Unexpected ISO member size ' + path)
        return self.read(start, length)

    def texture_name(self, slot):
        check(0 <= slot < self.texture_count, 'Invalid texture slot')
        at = self.textures + slot * 28 + 8
        return name(self.game[at:at+20])

    def asset(self, kind, slot):
        return self.lookup[kind, slot].read(self.archive)

    def inventory(self):
        yield 'type\tslot\tname\tsector\tsectors\tsha256'
        for e in self.entries:
            label = self.texture_name(e.slot) if e.kind == 'tex' else e.label
            yield f'{e.kind}\t{e.slot}\t{label}\t{e.sector}\t{e.sectors}\t{sha(e.read(self.archive))}'
