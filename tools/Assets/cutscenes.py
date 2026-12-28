"""Convert the locally supplied SLUS-21590 opening for the SALF test build.

Only read ISO members. Use the local cutscene importer's normal D3D9/ANP3
path with a filtered MOCAP directory; never edit the source projects.
"""
from __future__ import annotations

import argparse
import contextlib
from hashlib import sha256
import io
import json
import math
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import wave
import zlib

BASE = Path(__file__).resolve().parents[2]
OUTPUT = BASE / "build/cinematics"
from .disc import Disc, ISO, inspect_scm

# Pin all members before passing native model/animation data to the converter.
MEMBERS = {
    "SYSTEM.CNF": "7dfd31010500cc5628bfd5002ec128406d812a03cca6a5fd6b25c20610e885f7",
    "MAIN.SCM": "3cd356b27e6abedbcc59422840d96d31685f9de6911f9b968e544d5ce1ffdb32",
    "PS2/MOCAPPS2.DIR": "d4540bbd737a376618587cc301b8d0a1e08026d8c3934fe121427031931cf58a",
    "PS2/MOCAPPS2.IMG": "df3b99ab27a90f77702d65e0ce0cf3134646d363c0aaadea7e381435dc2bcee1",
    "AMERICAN.GXT": "57dab4df58c59b222a1c4cb3bdce074e3a12cc0cee643bc30f7c5ff2f9ac38af",
    "AUDIO/CUTSCENE/JERA1.VB": "a5019e202274746d90b375fcda20ff340f30b6ba99e50c15ffa3f466fe1b9c23",
    "PS2/GAME.DTZ": "570a7504048e8a0187b04b20fec63fc57c404c74b84e7d3ee19df8daab1a365b",
    "GTA3PS2.IMG": "a4de99ed3e96c4751b5573ab1d5b9680fba587b52b918bd98f993105dd9eb39e",
    "AUDIO/M_LOOKUP.BIN": "834b9704a30927c80e7555025f83c345145b527756cba76d400b57042fea0a31",
    "AUDIO/SET6/SFX67_PS.SDT": "d173f397f0c37286cf1ef7677e9c8e750b2ea0b47b60d5ff0c0b611bec705720",
    "AUDIO/SET6/SFX67_PS.RAW": "83a30d53a8464aaaa6cd87417a614e86f38cb0dfb161691e2b60ba562189f548",
}
PROJECTS = BASE.parent
MOCAP_DIR = "PS2/MOCAPPS2.DIR"
MOCAP_IMG = "PS2/MOCAPPS2.IMG"
SPEECH = "AUDIO/CUTSCENE/JERA1.VB"
LOOKUP = "AUDIO/M_LOOKUP.BIN"
SFX_INDEX = "AUDIO/SET6/SFX67_PS.SDT"
SFX_BANK = "AUDIO/SET6/SFX67_PS.RAW"
FPS = 60
SECTOR = 2048
CAM_HEADER = struct.Struct("<4sIff")
CAM_RECORD = struct.Struct("<8f")
DIR_RECORD = struct.Struct("<II24s")
DEFAULT_FFMPEG = PROJECTS / "sys2_newdark/local-ss2/ffmpeg/bin/ffmpeg.exe"


def require(ok, message):
    if not ok:
        raise ValueError(message)


def digest(path):
    return sha256(path.read_bytes()).hexdigest()


def write_json(path, obj):
    path.write_text(json.dumps(obj, ensure_ascii=False, indent=2, allow_nan=False) + "\n",
                    encoding="utf-8")


def read_inputs(iso):
    disc = Disc(iso)
    members = {}
    for name, expected in MEMBERS.items():
        start, size = disc.locate(name)
        require(0 < size <= 64 << 20, f"Bad ISO member size: {name}")
        data = disc.read(start, size)
        require(sha256(data).hexdigest() == expected, f"SLUS-21590: unsupported or damaged {name}")
        members[name] = data
    return members


def jera1_entries(members):
    """Return absolute-sector MOCAP members, keeping only the office scene."""
    selected, small_dir = {}, bytearray()
    bank = members[MOCAP_IMG]
    for start, count, name in DIR_RECORD.iter_unpack(members[MOCAP_DIR]):
        key = name.split(b"\0", 1)[0].decode("ascii").upper()
        if key not in ("JERA1.CUT", "JERA1.CAM", "JERA1.ANIM"):
            continue
        end = (start + count) * SECTOR
        require(count and end <= len(bank) and key not in selected, f"Bad MOCAP entry {key}")
        selected[key] = bank[start * SECTOR:end]
        small_dir.extend(DIR_RECORD.pack(start, count, name))
    require(len(selected) == 3, "JERA1 is missing CUT, CAM or ANIM data")
    return selected, bytes(small_dir)


def script_cameras(script):
    """Index immediate camera pairs in mission 7, in bytecode order, not time order.

    The script owns all waits, branches and interpolations. This diagnostic
    list must not replace VM execution. Relative offsets are byte offsets
    from the beginning of mission 7, not absolute file offsets.
    """
    meta = inspect_scm(script)
    first = meta['missions'][7]
    start, end = first['ip'], first['ip'] + first['size']
    data = script[8 + start:8 + end]
    require(data.startswith(b"\xea\x01\x3a\x03\x0aJER_A1\0"), "Mission 7 text table mismatch")
    require(b"\x0aJERA1\0" in script[8:8 + start], "No JERA1 scene reference in main section")
    # The two ranges are local functions of the pinned SLUS-21590 mission.
    # +2775: convoy. +15612: call the convoy and office, then outdoor dialogue.
    ranges = [("convoy", 2775, 4969), ("exterior", 15612, 16659)]
    shots = []

    def vector(pos):
        xyz = []
        for _ in range(3):
            size = {2: 0, 3: 1, 4: 2, 5: 3, 9: 4}.get(data[pos])
            require(size is not None, f"Variable camera parameter at mission 7 +{pos}")
            pos += 1
            value, = struct.unpack("<f", b"\0" * (4 - size) + data[pos:pos + size])
            require(math.isfinite(value), "Nonfinite camera coordinate")
            xyz.append(value)
            pos += size
        return xyz, pos

    for phase, low, high in ranges:
        for match in re.finditer(rb"\xb9\x00", data[low:high]):
            ip = low + match.start()
            eye, p = vector(ip + 2)
            require(data[p:p+5] == b"\x01\x01\x01\xba\x00", f"Invalid camera pair +{ip}")
            aim, p = vector(p + 5)
            require(data[p] == 7 and data[p+1] in (1, 2), f"Unrecognised camera switch +{ip}")
            style = data[p+1]
            ms = 0
            if style == 1:
                require(data[ip-6:ip-2] == b"\xb4\x02\x01\x08", f"Missing interpolation +{ip}")
                ms, = struct.unpack_from("<H", data, ip - 2)
            shots.append(dict(phase=phase, missionOffset=ip, fileOffset=8 + start + ip,
                              eye=eye, target=aim, switchStyle=style, interpolationMs=ms))
    require(len(shots) == 13, "Opening camera pair count mismatch")
    return dict(mission=7, textKey="JER_A1", fileOffset=8 + start, scene="JERA1", cameraPairs=shots)


def exterior_dialogue(members, gxt, out, mission_offset):
    """Follow the original mission's Soldier speech bindings after JERA1 clears.

    SFX lookup corresponds to MTA-VCS/tools/import_vcs_golf_audio.py.
    Scheduling remains with the mission's audio monitor.
    """
    from import_vcs_frontend import decode_vag, encode_wave
    scm = members["MAIN.SCM"]
    mission = scm[mission_offset:mission_offset + inspect_scm(scm)['missions'][7]['size']]
    lookup = [key for key, in struct.iter_unpack("<I", members[LOOKUP])]
    require(len(members[SFX_INDEX]) == 12 * len(lookup), "Mismatched mission audio index")
    cues = []
    folder = out / "exterior"
    folder.mkdir()
    for number in (*range(40, 44), *range(50, 61), *range(65, 82)):
        # IF 0@ == n, conditional branch, two typed label assignments,
        # then the global-to-local character handle transfer.
        branch = re.escape(b"\x1b\0\x0d\x07" + bytes([number]) + b"\x22\0\x06")
        assignment = (rb".{4}\x06\x00\x13\x0a(JERA1[A-Z]{2})\x00"
                      rb"\x06\x00\x14\x0a(JER1_\d\d|SJRA1[A-Z]{2})\x00\x35\x00\x15([\xcd-\xe5])(.)")
        if number>=78:
            assignment = (rb".{4}\x06\x00\x13\x0a(SX_FSC[A-Z0-9])\x00"
                          rb"\x04\x00\x15\x07\x9d\x06\x00\x14\x0a(SJRA1[A-Z]{2})\x00")
        match = re.search(branch + assignment, mission, re.DOTALL)
        require(match, f"Missing mission speech binding {number}")
        key, label, *speaker = match.groups()
        source=(speaker[0][0]-0xcd)*256+speaker[1][0] if speaker else -99
        name, text_key = key.decode("ascii"), label.decode("ascii")
        crc = zlib.crc32(key) ^ 0xffffffff
        require(lookup.count(crc) == 1, f"Missing or ambiguous audio key {name}")
        index = lookup.index(crc)
        offset, size, rate = struct.unpack_from("<III", members[SFX_INDEX], index * 12)
        vag = members[SFX_BANK][offset:offset+size]
        require(len(vag) == size and size > 48 and size % 16 == 0 and vag[:4] == b"VAGp"
                and struct.unpack_from(">II", vag, 12) == (size - 48, rate) and rate > 0,
                f"Malformed sample for {name}")
        samples = decode_vag(vag[48:])
        require(any(samples), f"Silent sample {name}")
        (folder / f"{name}.wav").write_bytes(encode_wave([samples], rate))
        cues.append(dict(id=number, key=name, subtitleKey=text_key, text=gxt["JER_A1"][text_key] if speaker else "",
                         speakerGlobal=source, missionOffset=match.start(),
                         sampleIndex=index, rate=rate, seconds=len(samples)/rate,
                         file=f"exterior/{name}.wav"))
    write_json(folder / "bindings.json", cues)
    return cues


def sample(curve, t):
    """PS2 CAM cubic keys. Closely spaced pairs indicate an instantaneous cut."""
    i = 1
    while i + 1 < len(curve) and (t >= curve[i][0] or curve[i][0] - curve[i-1][0] < .076):
        i += 1
    a, b = curve[i-1], curve[i]
    dt = b[0] - a[0]
    f = min(1., max(0., (t - a[0]) / dt)) if dt > 0 else 1.
    u = 1. - f
    n = (len(a) - 1) // 3
    if a[1:n+1] == a[1+2*n:]:
        return [u * a[j] + f * b[j] for j in range(1, n+1)]
    return [u**3 * a[j] + 3*f*u*u * a[j+2*n] + 3*f*f*u * b[j+n] + f**3 * b[j]
            for j in range(1, n+1)]


def write_camera(path, curves, origin):
    require(len(curves) == 4 and len(origin) == 3, "Bad camera layout")
    duration = curves[2][-1][0]
    require(0 < duration < 600, "Invalid camera duration")
    for curve, width in zip(curves, (4, 4, 10, 10)):
        require(len(curve) >= 2 and all(len(k) == width and all(map(math.isfinite, k)) for k in curve)
                and all(a[0] <= b[0] for a, b in zip(curve, curve[1:]))
                and abs(curve[-1][0] - duration) < .05, "Invalid CAM key times")
    frames = round(duration * FPS) + 1
    with path.open("wb") as fp:
        fp.write(CAM_HEADER.pack(b"CAM1", frames, FPS, duration))
        for i in range(frames):
            t = duration if i == frames - 1 else i / FPS
            fov, roll, eye, target = (sample(c, t) for c in curves)
            require(0.0 < fov[0] < 180 and math.dist(eye, target) > .0001, "Invalid camera frame")
            fp.write(CAM_RECORD.pack(*(v + origin[j] for vec in (eye, target)
                                        for j, v in enumerate(vec)), roll[0], fov[0]))
    return duration, frames


def write_audio(raw, output, scratch, ffmpeg):
    """Decode the single original stereo dialogue stream without changing time or pitch."""
    interleave = 8192
    require(raw and len(raw) % (interleave * 2) == 0, "Invalid PS-ADPCM bank length")
    args = [str(ffmpeg), "-nostdin", "-v", "error", "-y"]
    for channel in range(2):
        source = scratch / f"ch{channel}.vag"
        with source.open("wb") as fp:
            fp.write(struct.pack(">4sIIII28x", b"VAGp", 32, 0, len(raw) // 2, 32000))
            for pos in range(channel * interleave, len(raw), interleave * 2):
                fp.write(raw[pos:pos+interleave])
        args.extend(["-i", str(source)])
    args.extend(["-filter_complex", "[0:a][1:a]join=inputs=2:channel_layout=stereo:map=0.0-FL|1.0-FR",
                 "-c:a", "pcm_s16le", str(output)])
    subprocess.run(args, check=True)
    with wave.open(str(output), "rb") as wav:
        require((wav.getsampwidth(), wav.getframerate(), wav.getnchannels()) == (2, 32000, 2),
                "Expected 32 kHz stereo PCM16")
        require(wav.getnframes() == len(raw) // 32 * 28, "Missing audio samples")
        return wav.getnframes() / wav.getframerate()


class IsoView:
    """Read-only in-memory path adapter for import_cutscene_actors.build."""
    def __init__(self, members, name=""):
        self.members, self.name = members, name

    def __truediv__(self, name):
        return IsoView(self.members, name)

    def read_bytes(self):
        return self.members[self.name]

    def open(self, mode):
        require(mode == "rb", "ISO is read-only")
        return io.BytesIO(self.read_bytes())


@contextlib.contextmanager
def isolated_importer(actors, check, scratch):
    """Keep file outputs, compiler work and imported module state in this process."""
    prior = actors.ROOT, actors.donor_nodes, check.RESOURCE, tempfile.tempdir
    donor = actors.donor_nodes()
    try:
        actors.ROOT = scratch / "actors"
        actors.donor_nodes = lambda: donor
        check.RESOURCE = scratch
        tempfile.tempdir = str(scratch)
        with contextlib.chdir(scratch):
            yield
    finally:
        actors.ROOT, actors.donor_nodes, check.RESOURCE, tempfile.tempdir = prior


def convert_actors(scratch, out, members, filtered_dir, files, converter):
    """Reuse the project's actual SA retargeter, then compare against the original poses."""
    import import_cutscene_actors as actors
    import check_cutscene_native as check
    require(__debug__, "Validation requires Python without -O")
    view = IsoView({**members, MOCAP_DIR: filtered_dir})
    cast = check.original_cast(files["JERA1.CUT"])
    with isolated_importer(actors, check, scratch):
        actors.build(view, converter)
        model_folder = actors.ROOT / "model"
        animations = actors.ROOT / "motion"
        original = check.original_trees(files["JERA1.ANIM"])
        from . import facial
        source, (bindings, vertices, reference) = facial.collect(check,view,converter,{m for m,c in cast})
        faces = {name: facial.bake(check,source[name],original[name][1],
                 (model_folder / (name + '.dff')).read_bytes(),out/'faces',name) for name in facial.NAMES}
        poses = check.read_ifp(animations / "jera1.ifp")
        roots = check.roots(animations / "jera1.bin")
        require(poses.keys() == roots.keys() == {c for m, c in cast}, "Actor manifest mismatch")
        items = []
        for model, clip in cast:
            base = model_folder / model
            kind = json.loads(base.with_suffix(".json").read_text("utf-8"))["kind"]
            tags = check.read_dff(base.with_suffix(".dff"), kind)
            txd = base.with_suffix(".txd").read_bytes()
            require(txd[:4] == b"\x16\0\0\0", f"Invalid TXD for {model}")
            require(kind == "object" or tags <= poses[clip].keys(), f"Unbound skeleton {model}")
            duration, tracks = original[clip]
            end = max(int(k[-1, 4]) for k in poses[clip].values())
            check.check_root(roots[clip], tracks[0], end)
            n = check.check_pose(poses[clip], tracks, bindings[model], kind)
            if kind == "ped":
                if {1, 2, 3, 4, 5, 41, 51} <= bindings[model].keys():
                    joints = [(t, t) for t in (5,21,22,23,24,31,32,33,34,41,42,43,51,52,53)]
                    probes = [round(end*f/2)*2+1 for f in (.1,.5,.9)] + [360]
                else:
                    joints = [(s, t) for s, t in bindings[model].items() if s]
                    probes = [round(end*f/2)*2 for f in (.1,.5,.9)]
                check.compare_pose(model, reference[model], tracks, poses[clip], roots[clip], probes, joints)
            items.append(dict(model=model, animation=clip, kind=kind, seconds=duration,
                              comparedTracks=n, rootKeys=len(roots[clip][0]), endTick60=end))
        (animations / "jera1.ifp").replace(out / "actors.ifp")
        (animations / "jera1.bin").replace(out / "roots.bin")
        shutil.copytree(model_folder, out / "models")
        return {"bindings": items, "verticesChecked": vertices, "faces": faces}


def export(members, converter, ffmpeg, out, scratch):
    import import_cutscene as scene
    files, directory = jera1_entries(members)
    gxt = scene.read_gxt(members["AMERICAN.GXT"])
    movie = scene.cut_data(files["JERA1.CUT"], gxt)
    movie["camera"] = scene.camera_tracks(files["JERA1.CAM"])
    duration, frames = write_camera(out / "camera.bin", movie["camera"], movie["offset"])
    sound = write_audio(members[SPEECH], out / "dialogue.wav", scratch, ffmpeg)
    require(abs(sound-duration) < .05, "CAM and VB lengths disagree")
    prior = -1
    with (out / "cues.tsv").open("w", encoding="utf-8", newline="\n") as fp:
        for cue in movie["subtitles"]:
            require(prior <= cue["start"] < cue["finish"] <= duration * 1000,
                    f"Bad subtitle time: {cue['key']}")
            prior = cue["start"]
            text = " ".join(cue["text"].splitlines()).replace("\t", " ")
            fp.write(f"{cue['start']}\t{cue['finish']}\t{cue['key']}\t{text}\n")
    require(len(movie["subtitles"]) == 34, "Unexpected subtitle count")
    shots = script_cameras(members["MAIN.SCM"])
    write_json(out / "script-cameras.json", shots)
    exterior = exterior_dialogue(members, gxt, out, shots['fileOffset'])
    movie["actors"] = convert_actors(scratch, out, members, directory, files, converter)
    movie["durationSeconds"] = duration
    movie["audioSeconds"] = sound
    movie["samples"] = frames
    movie["fps"] = FPS
    write_json(out / "scene.json", movie)
    return {"scene": "JERA1", "cameraSeconds": duration, "audioSeconds": sound, "frames": frames,
            "cues": len(movie["subtitles"]), "actors": len(movie["actors"]["bindings"]),
            "scriptCameraPairs": len(shots["cameraPairs"]), "exteriorCues": len(exterior),
            "poseTracksChecked": sum(r["comparedTracks"] for r in movie["actors"]["bindings"]),
            "verticesChecked": movie["actors"]["verticesChecked"]}


def cached(out, inputs):
    try:
        prior = json.loads((out / "manifest.json").read_text("utf-8"))
        required = {"scene.json", "actors.ifp", "roots.bin", "camera.bin", "cues.tsv",
                    "script-cameras.json", "dialogue.wav", "exterior/bindings.json",
                    "faces/csplr.bin","faces/csjerry.bin","faces/csjerry.dff","faces/csplr.dff"}
        if prior["inputs"] == inputs and required <= prior["files"].keys() and all(
            (out / fname).resolve().is_relative_to(out.resolve()) and (out / fname).is_file()
            and digest(out / fname) == h for fname, h in prior["files"].items()
        ):
            return prior["validation"]
    except (KeyError, OSError, ValueError, AttributeError, TypeError):
        pass
    return None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--iso", type=Path, default=ISO)
    parser.add_argument("--converter", type=Path, default=BASE / "build/player/vcsconv.exe")
    parser.add_argument("--mta-tools", type=Path, default=PROJECTS / "MTA-VCS/tools")
    parser.add_argument("--ffmpeg", type=Path, default=shutil.which("ffmpeg") or DEFAULT_FFMPEG)
    parser.add_argument("--force", action="store_true", help="Rebuild even on a verified cache hit")
    args = parser.parse_args()
    sys.dont_write_bytecode = True
    sys.path.insert(0, str(args.mta_tools.resolve()))
    binary = args.converter.resolve(strict=True)
    ffmpeg = args.ffmpeg.resolve(strict=True)
    members = read_inputs(args.iso)
    sources = [args.mta_tools / s for s in ("import_cutscene.py", "import_cutscene_actors.py",
               "import_vcs_frontend.py", "check_cutscene_native.py", "vcs_model_assets.py",
               "vcs_traffic_animations.py")]
    sources += [BASE / "tools/Assets/facial.py", BASE / "tools/Assets/disc.py", Path(__file__), binary, ffmpeg,
                args.mta_tools.parent / "mods/deathmatch/resources/[traffic]/npchlc_traffic/ped_models/street.img"]
    inputs = MEMBERS.copy()
    inputs.update({path.name: digest(path) for path in sources})
    target = OUTPUT / "jera1"
    if not args.force and (result := cached(target, inputs)):
        print("Verified cache", json.dumps(result))
        return
    OUTPUT.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=OUTPUT, prefix="work-") as scratch_name:
        scratch = Path(scratch_name)
        out = scratch / "result"
        out.mkdir()
        result = export(members, binary, ffmpeg, out, scratch)
        files = {p.relative_to(out).as_posix(): digest(p) for p in sorted(out.rglob("*")) if p.is_file()}
        write_json(out / "manifest.json", {"inputs": inputs, "files": files, "validation": result})
        # Publish the manifest last so partial updates always miss validation.
        for fname in [*files, "manifest.json"]:
            (target / fname).parent.mkdir(parents=True, exist_ok=True)
            (out / fname).replace(target / fname)
    print("Validated", json.dumps(result))


if __name__ == "__main__":
    main()
