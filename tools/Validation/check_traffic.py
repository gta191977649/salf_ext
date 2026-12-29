"""Compare each installed traffic section with its independent US PS2 source."""
import hashlib
import struct
import subprocess
import tempfile
import zlib
from pathlib import Path

from tools.Assets.disc import Disc, ISO, ROOT, check, u32

BUILD = ROOT / "build"
FILE = Path("data/paths/traffic.dat")


def tables(disc):
    game = zlib.decompress(disc.file("PS2/GAME.DTZ"))
    exe = disc.file("SLUS_215.90")

    def block(field, size):
        start = u32(game, field)
        return game[start:start + size]

    def gather(field, count, size):
        table = u32(game, field)
        return b"".join(block(table + i * 4, size) for i in range(count))

    graph, zones = u32(game, 32), u32(game, 72)
    yield b"NODE", block(graph, 8387 * 10)
    yield b"LINK", block(graph + 0x7BA0, 17652 * 2)
    yield b"COST", block(graph + 0x7BA4, 17652)
    yield b"LANE", block(graph + 4, 3177 * 4)
    yield b"LIDX", block(graph + 8, 6354 * 2)
    info = block(zones + 16, 168 * 56)
    yield b"ZONE", b"".join(info[i:i+44] for i in range(0, len(info), 56))
    yield b"INFO", block(zones + 20, 335 * 72)
    yield b"CARS", block(64, 13 * 25 * 4)
    yield b"SIZE", block(68, 13 * 4)
    models = struct.unpack("<281I", block(60, 281 * 4))
    yield b"RATE", bytes(game[m + d] for m in models[170:] for d in (0x272, 0x275))
    yield b"PEDS", block(184, 71 * 16 * 4)
    peds = [m if m and game[m + 16] == 7 else 0 for m in models[:170]]

    def field(d):
        return b"".join(game[m + d:m + d + 4] if m else bytes(4) for m in peds)

    yield b"TYPE", field(52)
    yield b"DRIV", field(60)
    yield b"STAT", gather(140, 42, 52)
    yield b"SIDX", field(56)
    yield b"RELS", gather(136, 23, 12)
    for tag, address in [(b"GATE", 0x487498), (b"PLIM", 0x488004), (b"ILIM", 0x488008),
                         (b"CLIM", 0x48A9A8), (b"CMUL", 0x48A680), (b"PMUL", 0x48A67C)]:
        offset = address - 0xFF000
        yield tag, exe[offset:offset + 4]


def check_traffic(root, disc):
    blob = (root / FILE).read_bytes()
    check(blob[:16] == struct.pack("<4sI8s", b"VCTF", 1, b"US\x0021590"), "Traffic version")
    check(blob[-64:] == hashlib.sha256(blob[:-64]).hexdigest().encode(), "Traffic checksum")
    at, count = 16, 0
    for name, expected in tables(disc):
        tag, size = struct.unpack_from("<4sI", blob, at)
        at += 8
        check(name == tag and expected == blob[at:at + size], f"Wrong traffic table {name!r}")
        at += size
        count += 1
    check(at == len(blob) - 64, "Trailing traffic data")
    print(f"Verified all {count} traffic sections against the US disc ({len(blob)} bytes)")
    return blob


def check_offline(blob):
    with tempfile.TemporaryDirectory(dir=BUILD, prefix="traffic-test-") as lab:
        path = Path(lab) / FILE
        path.parent.mkdir(parents=True)

        def run(data, success):
            path.write_bytes(data)
            result = subprocess.run([BUILD / "check_assets.exe", "--traffic", lab], cwd=lab,
                                    capture_output=True, text=True, timeout=20)
            check(result.returncode == (0 if success else 1), result.stdout + result.stderr)

        run(blob, True)
        run(blob[:-1], False)
        run(blob + b"x", False)
        bad = bytearray(blob)
        bad[200] ^= 1
        run(bad, False)
        for index in (4, 16, 20, 24 + 6):
            bad = bytearray(blob[:-64])
            bad[index] ^= 1
            run(bad + hashlib.sha256(bad).hexdigest().encode(), False)
        print("Verified offline reload and rejection of seven damaged files")


if __name__ == "__main__":
    check_offline(check_traffic(BUILD / "sandbox/update/gtavcs", Disc(ISO)))
