"""Build a small SA exterior pack around the real INITPLA spawn, without editing GTA."""
from collections import Counter
import json
import math
import re
import struct


def available_ids(sa, first):
    """Avoid all IDE declarations, including inactive data files."""
    if not (sa / "data/gta.dat").is_file() or not 15000 <= first < 20000:
        raise ValueError("Expected an SA root and an initial object ID in [15000, 20000)")
    used = set()
    for path in (sa / "data").rglob("*.ide"):
        used.update(map(int, re.findall(r"(?m)^\s*(\d+)[,\s]", path.read_text("latin1"))))
    return (i for i in range(first, 20000) if i not in used)


def ipl_quaternion(rot):
    # compose Z-X-Y orientation of the source frame. SA negates the imaginary
    # part while loading an IPL record, so write the conjugate.
    x, y, z = (math.radians(a) / 2 for a in rot)
    cx, cy, cz = math.cos(x), math.cos(y), math.cos(z)
    sx, sy, sz = math.sin(x), math.sin(y), math.sin(z)
    return (cz * -sx * cy + sz * cx * sy, -cz * cx * sy - sz * sx * cy,
            -cz * sx * sy - sz * cx * cy, cz * cx * cy - sz * sx * sy)


def transform(v, position, q):
    """Apply the SA file quaternion to local COL3 vertices."""
    a, b, c = v
    x, y, z, w = q
    if abs(x) <= 0.05 and abs(y) <= 0.05:
        angle = math.acos(max(-1, min(1, w))) * (2 if z < 0 else -2)
        return (position[0] + a*math.cos(angle) - b*math.sin(angle),
                position[1] + a*math.sin(angle) + b*math.cos(angle), position[2]+c)
    tx, ty, tz = 2*(y*c-z*b), 2*(z*a-x*c), 2*(x*b-y*a)
    return (position[0] + a - w*tx + y*tz-z*ty, position[1] + b - w*ty + z*tx-x*tz,
            position[2] + c - w*tz + x*ty-y*tx)


def floors(col, position, q, xy):
    """Intersect a vertical ray at the player XY with this placed COL3's triangle mesh."""
    if col[:4] != b"COL3" or struct.unpack_from("<I", col, 4)[0] != len(col)-8:
        raise ValueError("Invalid SA COL3 model")
    count = struct.unpack_from("<H", col, 76)[0]
    vertices, faces = struct.unpack_from("<II", col, 96)
    points = {}

    def vertex(i):
        if i not in points:
            offset = vertices + 4 + 6*i
            if offset + 6 > faces + 4:
                raise ValueError("Collision vertex exceeds table")
            xyz = tuple(n / 128 for n in struct.unpack_from("<3h", col, offset))
            points[i] = transform(xyz, position, q)
        return points[i]

    x, y = xy
    for face in range(count):
        i, j, k = struct.unpack_from("<3H", col, 4 + faces + 8*face)
        a, b, c = vertex(i), vertex(j), vertex(k)
        det = (b[0]-a[0])*(c[1]-a[1]) - (b[1]-a[1])*(c[0]-a[0])
        if abs(det) < 1e-8:
            continue
        u = ((x-a[0])*(c[1]-a[1]) - (y-a[1])*(c[0]-a[0])) / det
        v = ((b[0]-a[0])*(y-a[1]) - (b[1]-a[1])*(x-a[0])) / det
        if u >= -1e-6 and v >= -1e-6 and u+v <= 1.000001:
            # SA's CColTrianglePlane uses (C-A) cross (B-A), opposite to det.
            yield (a[2] + u*(b[2]-a[2]) + v*(c[2]-a[2]), face, det < 0)


def generate(game, disc, out, spawn, args):
    import convert as cv
    import renderware
    from modelnames import NameRegistry
    from ps2 import Level
    if not (1 <= args.radius <= 800 and math.isfinite(args.z_offset)):
        raise ValueError("Radius must be in [1,800] and the Z offset must be finite")
    ids = available_ids(args.sa, args.first_id)
    level = Level(disc, "MAINLA")
    entities = {idx: (model, matrix, area) for idx, model, matrix, area in game.entities()}
    groups = cv.level_items(level, 2, cv.linked_models(game), entities)
    # JERA1 stage: entity 5793 swaps 1518 (exterior) for 6466
    # (office) in MAINLA. Keep both, isolated with SA interior IDs.
    swap, = [s for s in level.swaps if s[1] == 702504715 and s[2] == 1]
    office = (1, cv.interior_dimension(level.name, swap[5], swap[2]))
    with (disc / "GTA3PS2.IMG").open("rb") as archive:
        collisions = cv.load_collisions(game, archive)
    lib = cv.LevelAssets(level, level.img.read_bytes(), level.resources())
    report = {"effects": Counter(), "surfaces": Counter(), "empty_render_models": []}
    from tools.Assets.ide import ModelDefinitions, definitions
    metadata = ModelDefinitions(game, cv)
    model_names = NameRegistry(19)
    assets, columns, texture_groups = {}, {}, []
    models, placements, hits = {}, [], []
    sx, sy, sz = spawn
    offset = args.z_offset
    for key, parts in sorted(groups.items()):
        scope, entity, model, mode = key
        if scope not in ((0, 0), office) or mode != "high":
            continue
        interior = 2 if scope == office else 0
        # A compressed visual and its collision may have very different
        # origins (notably the approach road's PS2 model 1530).
        source = entities.get(entity)
        col_ptr = cv.u32(game.data, game.model(model) + 20)
        near_collision = False
        if source and col_ptr:
            dx, dy, dz, r = struct.unpack_from("<4f", game.data, col_ptr)
            matrix = source[1]
            center = tuple(matrix[12+i] + dx*matrix[i] + dy*matrix[4+i] + dz*matrix[8+i] for i in (0, 1))
            near_collision = math.dist(center, spawn[:2]) <= args.radius + r
        if not interior and not near_collision and all(
                math.dist(instance.bounds[:2], spawn[:2]) > args.radius + instance.bounds[3] + 10
                for instance, *_ in parts.values()):
            continue
        result = cv.make_model(game, key, parts, lib, collisions, report, model_names, f"bx{model}")
        if not result:
            continue
        attrs, _, place, geometry, collision, bounds, footprint, textures, name, effects = result
        left, bottom, right, top = footprint
        dx, dy = max(0, left-sx, sx-right), max(0, bottom-sy, sy-top)
        if not interior and not (near_collision and collision) and math.hypot(dx, dy) > args.radius:
            continue
        # Do not drop an entire building if one render pass has no collision.
        col = cv.fit_light_bounds(cv.fit_collision_bounds(collision, bounds), effects)
        col = col[:8] + name.encode("ascii").ljust(22, b"\0") + col[30:]
        if name not in models:
            slot = next(ids, None)
            if slot is None:
                raise ValueError("Insufficient unused SA model IDs in selected range")
            assets[name + ".dff"] = geometry
            columns[name] = col
            info = {"id": slot, "name": name, **metadata.read(model, attrs, mode), "txd": "generic",
                    "drawDistance": max(60, min(300, float(attrs["lodDistance"]))),
                    "triangles": struct.unpack_from("<H", col, 76)[0]}
            models[name] = info
            if textures:
                texture_groups.append((info, {tex: lib.hashes[tex] for tex in textures}))
        elif columns[name] != col or assets[name + ".dff"] != geometry:
            raise ValueError(f"Non-unique model binding {name}")
        x, y, z = (float(place[f"pos{axis}"]) for axis in "XYZ")
        pos = (x, y, z + offset)
        q = ipl_quaternion(float(place[f"rot{axis}"]) for axis in "XYZ")
        placements.append({"entity": entity, "name": name, "id": models[name]["id"], "interior": interior,
                           "position": pos, "rotationIPL": q})
        if interior:
            continue
        for altitude, face, up in floors(col, pos, q, (sx, sy)):
            hits.append({"name": name, "entity": entity, "face": face, "worldZ": altitude,
                         "gapToSpawn": sz + offset - altitude, "up": up})

    if not any(hit["up"] and -0.5 < hit["gapToSpawn"] < 4 for hit in hits):
        raise ValueError(f"Missing floor at original spawn: {hits}")
    if not any(p["interior"] == 2 and p["entity"] == swap[0] for p in placements):
        raise ValueError("JERA1 office was not resolved")
    assets.update(cv.pack_texture_dictionaries({"bxtx": texture_groups}))
    colfile = b"".join(columns.values())
    assets["bxbase.col"] = colfile
    renderware.img(out / "baxter.img", sorted(assets.items()))
    (out / "baxter.col").write_bytes(colfile)
    inst = [f'{p["id"]}, {p["name"]}, {p["interior"]}, ' + ', '.join(f'{v:.9f}' for v in (*p["position"], *p["rotationIPL"])) + ', -1'
            for p in placements]
    (out / "baxter.ide").write_text(definitions(models.values()), encoding="ascii")
    (out / "baxter.ipl").write_text("\n".join(["inst", *inst, "end", ""]), encoding="ascii")
    summary = {"gameSpawn": [sx, sy, sz + offset], "radius": args.radius, "zOffset": offset,
               "office": {"swapHash": swap[1], "entity": swap[0], "model": swap[4], "interior": 2},
               "modelCount": len(models), "placementCount": len(placements), "txdCount": len(assets)-len(models)-1,
               "triangleCount": sum(m["triangles"] for m in models.values()),
               "spawnRayHits": sorted(hits, key=lambda hit: abs(hit["gapToSpawn"]))}
    (out / "baxter.json").write_text(json.dumps({**summary, "models": list(models.values()),
                                                "placements": placements}, indent=2) + "\n", encoding="utf8")
    return summary
