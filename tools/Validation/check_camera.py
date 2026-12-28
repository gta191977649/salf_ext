"""Compare consecutive SA draw and animation samples with the local JERA1 track."""
import argparse
import json
import math
import struct
from bisect import bisect_right
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HEADER = struct.Struct("<4sIff")
CAMERA = struct.Struct("<8f")


def reference(path):
    data = path.read_bytes()
    magic, count, rate, seconds = HEADER.unpack_from(data)
    if (magic != b"CAM1" or count < 2 or rate != 60 or
            len(data) != HEADER.size + count * CAMERA.size or
            not math.isclose(seconds, (count - 1) / rate, abs_tol=.001)):
        raise ValueError("Invalid reference camera")
    return [row[-1] for row in CAMERA.iter_unpack(data[HEADER.size:])]


def compare_motion(rows, reference_rows):
    """Align by fractional source time, never by the render frame number."""
    times = [row[0] for row in reference_rows]
    if times != sorted(times):
        raise ValueError("Reference time reversed")
    errors = {"head": [], "rightHand": []}
    for sample in rows:
        i = bisect_right(times, sample[0])
        if not 0 < i < len(times):
            continue
        a, b = reference_rows[i - 1:i + 1]
        fraction = (sample[0] - a[0]) / (b[0] - a[0])
        for bone, start in (("head", 2), ("rightHand", 5)):
            expected = [a[j] + (b[j] - a[j]) * fraction for j in range(start, start + 3)]
            errors[bone].append(math.dist(sample[start:start + 3], expected) * 1000)
    if len(errors["head"]) < 2:
        raise ValueError("The two runs do not share enough samples")
    report = {"paired": len(errors["head"])}
    for bone, values in errors.items():
        values.sort()
        report[bone] = {f"p{p}mm": round(values[math.ceil(len(values) * p / 100) - 1], 3)
                        for p in (50, 95, 100)}
    return report


def trace(log, fovs, poses):
    session = log.rsplit("HOST attaching pid=", 1)[-1]
    if "FAULT ip=" in session or "HOST FAIL" in session:
        raise ValueError("Host failed in this session")
    last = None
    views = []
    actors = {17: [], 18: []}
    for line in session.splitlines():
        if line.startswith("VIEW "):
            row = line.split()
            if len(row) < 4:
                raise ValueError(f"Incomplete view at {line}")
            tick, frame, actual = int(row[1]), int(row[2]), float(row[3])
            if not 0 <= frame < len(fovs) or (last is not None and frame < last):
                raise ValueError(f"Invalid camera progression at {line}")
            # Early probes reported the upcoming frame. Current probes log
            # the applied sample directly, before scheduling the next pose.
            drawn = frame if row[4:5] == ["applied"] else last
            last = frame
            if drawn is None:
                continue
            if not math.isfinite(actual) or not math.isfinite(fovs[drawn]):
                raise ValueError("Nonfinite FOV")
            views.append((tick, drawn, actual))
            if drawn == len(fovs) - 1:
                break
        elif poses and line.startswith("POSE "):
            row = line.split()
            values = tuple(map(float, row[2:]))
            if len(values) != 8 or not all(map(math.isfinite, values)) or int(row[1]) not in actors:
                raise ValueError(f"Invalid pose at {line}")
            actors[int(row[1])].append(values)
    return views, actors


def root_tracks(path):
    data = path.read_bytes()
    magic, frames, count = struct.unpack_from("<4sII", data)
    if magic != b"ACT2" or len(data) != 12 + count * (24 + frames * 24):
        raise ValueError("Invalid actor reference")
    roots = {}
    for i in range(count):
        pos = 12 + i * (24 + frames * 24)
        actor, = struct.unpack_from("<I", data, pos)
        if actor in (17, 18):
            roots[actor] = list(struct.iter_unpack("<3f12x", data[pos + 24:pos + 24 + frames * 24]))
    return roots


def inspect(log, fovs, require_end=False, poses=False, compare=None, roots=None):
    poses = poses or compare is not None
    views, actors = trace(log, fovs, poses)
    if len(views) < 2 or views[-1][1] - views[0][1] < 60:
        raise ValueError("Need at least one second of camera motion")
    if require_end and views[-1][1] + 1 != len(fovs):
        raise ValueError("Cutscene has not reached the final sample")
    failures = [(ms, f, a) for ms, f, a in views if abs(a - fovs[f]) > .01]
    if failures:
        ms, f, a = failures[0]
        raise ValueError(f"FOV mismatch on {len(failures)}/{len(views)} draws. "
                         f"First at {ms} ms, key {f}, saw {a}, expected {fovs[f]:.5f}")
    report = {
        "draws": len(views), "firstKey": views[0][1], "lastKey": views[-1][1],
        "maxErrorDegrees": max(abs(a - fovs[f]) for _, f, a in views),
        "fovChanges": sum(fovs[a[1]] != fovs[b[1]] for a, b in zip(views, views[1:])),
    }
    if poses:
        for actor, rows in actors.items():
            expected = len(views) - int(views[-1][1] == len(fovs) - 1)
            if len(rows) != expected or len(rows) < 2:
                raise ValueError(f"Incomplete trace of actor {actor}")
            drift = max(abs(r[0] - r[1]) for r in rows)
            rewinds = sum(b[1] < a[1] - .002 for a, b in zip(rows, rows[1:]))
            if drift > .005 or rewinds:
                raise ValueError(f"Actor {actor} rewound {rewinds} times, maximum error {drift:.5f} keys")
            span = (rows[-1][0] - rows[0][0]) / 60
            if span <= 0:
                raise ValueError(f"Actor {actor} did not move")
            # An authored hold can also keep both bones still. Exclude those
            # intervals only when the reference translation stays at rest.
            root = roots.get(actor) if roots else None
            if root is not None and len(root) != len(fovs):
                raise ValueError("Camera and actor track lengths differ")
            since = rows[0][0]
            held = 0.
            for a, b in zip(rows, rows[1:]):
                if a[2:] != b[2:]:
                    since = b[0]
                elif root and math.dist(root[int(a[0])], root[int(b[0])]) < .00001 and int(a[0]) != int(b[0]):
                    since = b[0]
                held = max(held, b[0] - since)
            if held > 30:
                raise ValueError(f"Actor {actor} has stale skin matrices for {held / 60:.3f} seconds")
            report[str(actor)] = dict(samples=len(rows), rewinds=rewinds,
                                      maxErrorKeys=round(drift, 6),
                                      longestHeldPoseMs=round(held * 1000 / 60, 2),
                                      updatesPerSecond=round((len(rows) - 1) / span, 1))
    if compare is not None:
        inspect(compare, fovs, poses=True, roots=roots)
        _, other = trace(compare, fovs, True)
        report["comparison"] = {str(actor): compare_motion(rows, other[actor])
                                for actor, rows in actors.items()}
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", type=Path, default=ROOT / "build/sandbox/host.log")
    parser.add_argument("--camera", type=Path, default=ROOT / "build/cinematics/jera1/camera.bin")
    parser.add_argument("--require-end", action="store_true")
    parser.add_argument("--poses", action="store_true")
    parser.add_argument("--actors", type=Path, default=ROOT / "build/sandbox/update/gtavcs/.install/retarget/jera1/actors.bin")
    parser.add_argument("--compare", type=Path, help="Compare bones against a second host log, ideally at higher FPS")
    args = parser.parse_args()
    try:
        result = inspect(args.host.read_text(errors="replace"), reference(args.camera),
                         args.require_end, args.poses, args.compare.read_text(errors="replace") if args.compare else None,
                         root_tracks(args.actors) if args.poses or args.compare else None)
    except (ValueError, OSError, struct.error) as exc:
        parser.error(str(exc))
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
