"""Stage the non-cutscene actors and script animation groups from the USA disc."""
from tools.Assets.player_assets import (DEFAULT_ISO, ROOT, canonical_txd, load_disc, require, verify_ped)
import tempfile
from pathlib import Path
import sys, subprocess, struct
sys.path[:0]=['D:/dev/MTA-VCS/tools','D:/dev/mta_map_tools']
from ps2 import GameData, u32
from vcs_model_assets import adapt_pedestrian

def convert(path=DEFAULT_ISO):
    disc=load_disc(path,False)
    game=GameData(disc)
    out=ROOT/'build/player'
    raw=game.data
    pal=u32(raw,0x90)
    with tempfile.TemporaryDirectory(dir=out) as tmp, (disc/'GTA3PS2.IMG').open('rb') as img:
        work=Path(tmp)
        (work/'game.dat').write_bytes(raw)
        gestures(disc,raw,out)
        for mid,name in [(11,'army'),(135,'jerry'),(151,'sarge')]:
            ptr=game.model(mid)
            require(ptr and raw[ptr+16]==7,'bad ped record')
            tx=u32(raw,game.stream+8)+struct.unpack_from('<h',raw,ptr+30)[0]
            for n,ext,result,magic in [(mid,'mdl','dff',b'ldm\0'),(tx,'tex','txd',b'xet\0')]:
                data=game.stream_asset(img,n)
                require(data[:4]==magic,'bad stream member')
                (work/f'{name}.{ext}').write_bytes(data)
                subprocess.run([str(out/'vcsconv.exe'),'-v','36003','-g','game.dat',f'{name}.{ext}',f'{name}.{result}'],cwd=work,capture_output=True,check=True,timeout=60)
            model=adapt_pedestrian((work/f'{name}.dff').read_bytes(),name,raw[ptr:ptr+0xfc],raw[pal:pal+720])
            texture=canonical_txd((work/f'{name}.txd').read_bytes())
            print(mid,name,verify_ped(model,texture,player=False)['vertices'])
            (out/f'vc{name}.dff').write_bytes(model)
            (out/f'vc{name}.txd').write_bytes(texture)
def pose_tracks(data, tree):
    """Retarget partial poses that animate the hips without a root track."""
    from vcs_traffic_animations import (TREE, TRACK, FRAME, ANP3_RATE, BONE_TAGS, unit,
                                        read_animation, rotation_sampler, multiply)
    sequence, name, count, seconds = TREE.unpack_from(data, tree)
    channels = [TRACK.unpack_from(data, sequence + k * TRACK.size) for k in range(count)]
    active = {BONE_TAGS.get(b, b) for flags, n, _, b, _ in channels if n and flags & 1}
    if 0 in active or active.isdisjoint({1, 41, 51}):
        return read_animation(data, tree, upper_body=True)
    end = round(seconds * ANP3_RATE)
    tracks = {}
    for flags, n, offset, tag, _ in channels:
        if not n or not flags & 1:
            continue
        bone = BONE_TAGS.get(tag, tag)
        require(bone not in tracks, 'duplicate pose track')
        layout = FRAME[bool(flags & 2)]
        elapsed = 0.
        frames = []
        for frame in layout.iter_unpack(data[offset:offset+n*layout.size]):
            elapsed += frame[4]
            tick = round(elapsed * ANP3_RATE)
            require(0 <= tick <= end, 'invalid partial animation time')
            frames.append((tick, unit(frame[:4]), frame[5:]))
        if frames[-1][0] < end:
            frames.append((end, *frames[-1][1:]))
        tracks[bone] = frames
    if 2 in tracks:
        spine = rotation_sampler(tracks[2])
        for tag in active.intersection({41, 51}):
            require(not tracks[tag][0][2] and not tracks[2][0][2], 'translated thigh or spine')
            thigh = rotation_sampler(tracks[tag])
            tracks[tag] = [(t, multiply(spine(t), thigh(t)), ()) for t in range(end+1)]
    return tracks

def gestures(disc,raw,out):
    from vcs_traffic_animations import GROUP,block_trees,name_of,write_ifp
    from tools.Assets import ped_skeleton
    from tools.Build.sandbox import SOURCE
    mgr=u32(raw,0x80)
    base=mgr+200*GROUP.size
    trees,blocks,_,count=struct.unpack_from("<4I",raw,base+990*56+12)
    byname={name_of(raw[blocks+i*48:blocks+i*48+20]):i for i in range(count)}
    bank={}
    bindings=[]
    # Combat groups reuse association IDs. Select by group and ID together
    # so baseball clips cannot replace the hand-to-hand animations.
    selected = {0: {1, 40, 132, 153, 157}, 7: {214, 215, 216}, 10: {218}}
    required = set().union(*selected.values())
    for g in (0,7,10,25,28,67,74,80,81,84,86,88,92,93,96,98,120,121):
        _,name,start,n=GROUP.unpack_from(raw,mgr+GROUP.size*g)
        index=byname[name_of(name)]
        data,addrs=block_trees(raw,disc/'GTA3PS2.IMG',index,blocks+48*index,trees)
        offsets={name_of(data[ptr+4:ptr+28]):ptr for ptr in addrs}
        for ordinal in range(start,start+n):
            p=base+ordinal*56
            aid=u32(raw,p)
            if g in selected and aid not in selected[g]:
                continue
            require('v'+str(aid) not in bank, f'duplicate script animation {g}:{aid}')
            required.add(aid)
            name=name_of(raw[p+4:p+48])
            tracks=pose_tracks(data,offsets[name])
            bank['v'+str(aid)]=tracks
            bindings.append(f'{g} {aid} {u32(raw,p+52)} {name}\n')
    require(len(bank)==len(required),'missing gestures')
    (out/'vcposes.tsv').write_text(''.join(bindings))
    target = ped_skeleton.neutral((SOURCE/'anim/ped.ifp').read_bytes())
    (out/'vcposes.ifp').write_bytes(ped_skeleton.retarget_bank(write_ifp(bank,b'vcposes'), target))

def refresh_lab_poses():
    """Refresh just the script animations, preserving other converted members."""
    from tools.Build.sandbox import LAB, paths
    import shutil
    paths()
    disc = load_disc(DEFAULT_ISO, False)
    out = ROOT / 'build/player'
    gestures(disc, GameData(disc).data, out)
    dest = LAB / 'update/gtavcs'
    path = dest / 'models/baxter.img'
    require(path.resolve() == path, 'unexpected animation archive target')
    raw = path.read_bytes()
    magic, count = struct.unpack_from('<4sI', raw)
    require(magic == b'VER2' and 0 < count < 65536, 'bad animation archive')
    directory = bytearray(raw[:((8 + 32 * count + 2047) // 2048) * 2048])
    replaced = 0
    for i in range(count):
        pos = 8 + 32 * i
        off, sectors, extra, name = struct.unpack_from('<IHH24s', raw, pos)
        require(not extra and (off + sectors) * 2048 <= len(raw), 'bad animation archive member')
        data = raw[off * 2048:(off + sectors) * 2048]
        if name.rstrip(b'\0') == b'vcposes.ifp':
            replaced += 1
            data = (out / 'vcposes.ifp').read_bytes()
        struct.pack_into('<IH', directory, pos, len(directory) // 2048, (len(data) + 2047) // 2048)
        directory += data
        directory += bytes(-len(directory) % 2048)
    require(replaced == 1, 'expected one script animation bank')
    with tempfile.TemporaryDirectory(dir=path.parent) as tmp:
        staged = Path(tmp) / path.name
        staged.write_bytes(directory)
        staged.replace(path)
    shutil.copyfile(out / 'vcposes.tsv', dest / 'data/vcposes.tsv')


if __name__ == '__main__':
    if sys.argv[1:] == ['--refresh-lab-poses']:
        refresh_lab_poses()
    else:
        convert()
