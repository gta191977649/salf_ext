"""Stage requested PS2 named objects. No SCM output or script rewriting."""
from pathlib import Path
import re,sys,struct,collections,json
from tools.Assets.disc import ISO,Disc,ROOT,check,sha,inspect_scm
from tools.Assets.player_assets import DiscFile,DIGESTS
from tools.Assets.ide import ModelDefinitions
from tools.Build.sandbox import SOURCE
sys.path[:0]=['D:/dev/MTA-VCS/tools','D:/dev/mta_map_tools']
import convert as cv,renderware
from ps2 import GameData,Instance,u32
from modelnames import NameRegistry
from import_vcs_traffic import model_name_key
OUT=ROOT/'build/script_assets'
# Asset selection only. Runtime resolves negative operands through the original model-name directory.
NATIVE_PICKUPS={'HEALTH','BODYARMOUR','INFO','BRIBE','KILLFRENZY','PICKUPSAVE'}
def numeric_objects(scm):
    """Find constant model arrays consumed by CREATE_OBJECT in the same segment."""
    import subprocess
    build = ROOT / "build"
    check((build / "disc/main.scm").read_bytes() == scm, "object scan is for a different image")
    scan = subprocess.check_output([build / "scm.exe", "scan", build / "disc", "all"], timeout=60)
    # Preserve map identity for models that are only forwarded through a call.
    # A second dedicated ID there would defeat matching of static IPL copies.
    city = (build / "city/city.ide").read_text("latin1")
    mapped = {int(mid) for mid in re.findall(r"(?im)^\s*\d+,\s*vcw(\d+),", city)}
    return referenced_models(scan.splitlines(), mapped)


def referenced_models(lines, mapped=frozenset()):
    # The scanner prints local operands relative to the current call frame.
    # Do not merge reused local slots across functions or script segments.
    bases, values, result, forwarded = set(), {}, set(), set()
    scopes = collections.Counter()
    for line in lines:
        fields = line.split()
        segment, opcode = fields[1], fields[3]
        if opcode in (b"op=0026", b"op=0238"):
            scopes[segment] += 1
        if opcode in (b"op=037a", b"op=037b"):
            # A model literal can be passed to a helper that fills a global
            # table. Match the argument in its caller before changing scopes.
            for argument in fields[5:]:
                name = argument.split(b"=")[0]
                if name.startswith((b"$", b"@")) and name[1:].isdigit():
                    scope = scopes[segment] if name.startswith(b"@") else None
                    forwarded.update(values.get((segment, scope, int(name[1:])), ()))
        if opcode not in (b"op=0092", b"op=01aa", b"op=02e2"):
            continue
        create = opcode != b"op=02e2"
        dst = fields[4].split(b"=")[0]
        if create and dst.isdigit():
            result.add(int(dst))
        if not dst.startswith((b"$", b"@")):
            continue
        local = dst.startswith(b"@")
        key = (segment, scopes[segment] if local else None, int(dst[1:]))
        if create:
            bases.add(key)
        elif fields[5].isdigit():
            values.setdefault(key, set()).add(int(fields[5]))
    for segment, scope, base in bases:
        while (segment, scope, base) in values:
            result.update(values[segment, scope, base])
            if scope is not None:
                break
            base += 1
    return result | (forwarded - mapped)


def empire_models(elf, source):
    """Resolve the three normal and three damaged models per business from SLUS-21590."""
    for slot in range(6, 42):
        address = u32(elf, 0x488068 - 0xff000 + slot * 4) - 0xff000
        check(0 <= address <= len(elf) - 24, 'invalid empire model address')
        name = elf[address:address+24].split(bytes(1))[0].decode('ascii')
        check(name.startswith('eb_'), 'invalid empire building name')
        yield name.upper(), source[model_name_key(name.upper())]


def export(extend=False):
    iso=Disc(ISO)
    scm=iso.file('MAIN.SCM')
    m=inspect_scm(scm)['model_table']+8
    p=m+12+2*u32(scm,m+8)
    names={scm[p+4+i*24:p+28+i*24].split(b'\0')[0].decode() for i in range(u32(scm,p))}
    names.discard('')
    check(NATIVE_PICKUPS<=names and len(names)==104,'missing PS2 script objects')
    files={}
    for name in ['PS2/GAME.DTZ','GTA3PS2.IMG']:
        files[name]=iso.file(name)
        check(sha(files[name])==DIGESTS[name],name)
    disc=DiscFile(files)
    game=GameData(disc)
    metadata=ModelDefinitions(game,cv)
    definitions=[]
    source={u32(game.data,game.model(i)+8):i for i in range(game.model_count) if game.model(i)}
    # The SCM directory may name a single member of a family. Other variants
    # are addressed by positive model number, with no name in the directory.
    variants={name[:-1]+c for name in names if name[-1].isalpha()
              for c in 'ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789'}
    names.update(name for name in variants if model_name_key(name) in source)
    shared=u32(game.data,u32(game.data,u32(game.data,96))+2*28)
    used=set(range(19000,19085))|set(range(4763,4804))|set(range(3136,3164))
    from tools.Build.mission_pack import OMITTED_MAP_DIRS
    excluded = set()
    for ide in [*(SOURCE/'data').rglob('*.ide'),ROOT/'build/city/city.ide']:
        pool = excluded if ide.parent.name.lower() in OMITTED_MAP_DIRS else used
        pool.update(map(int,re.findall(r'(?m)^\s*(\d+)[,\s]',ide.read_text('latin1'))))
    previous = []
    if extend:
        previous = json.loads((OUT / "assets.json").read_text())
        definitions = json.loads((OUT / "definitions.json").read_text())
        check(len(previous) == len(definitions), "script object metadata mismatch")
        used.update(row[2] for row in previous)
    # Preserve existing free-slot order. Extra props may reuse SA scenery
    # slots omitted from both the VCS DAT and the host streaming directory.
    slots = range(19999, 1099, -1)
    ids = iter([i for i in slots if i not in used and i not in excluded] +
               [i for i in slots if i not in used and i in excluded])
    identity=(1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1)
    inst=Instance(0,4,-1,0,(),identity,False)
    OUT.mkdir(exist_ok=True)
    rows=list(previous)
    with (disc/'GTA3PS2.IMG').open('rb') as archive:
        col=cv.load_collisions(game,archive)
        requested = [(name, source[model_name_key(name)]) for name in sorted(names - NATIVE_PICKUPS)]
        requested.extend(empire_models(iso.file('SLUS_215.90'), source))
        named = {mid for _, mid in requested}
        for mid in sorted(numeric_objects(scm) - named):
            if 370 <= mid < game.model_count and game.model(mid) and game.data[game.model(mid) + 16] == 1:
                requested.append((f"MODEL_{mid}", mid))
        existing = {row[1] for row in previous}
        for name, model in requested:
            if f'vco{model}' in existing:
                continue
            if not game.stream_asset(archive,model):
                print('No streamed geometry',name,model)
                continue
            key=f'vco{model}' 
            report=dict(missing_prop_textures={},empty_render_models=[],effects=collections.Counter(),surfaces=collections.Counter())
            assets=cv.StreamAssets(game,archive,model,report,shared_dictionary=shared)
            parts={0:(inst,identity,(model,identity,0),None)}
            result=cv.make_model(game,((0,0),-1,model,'high'),parts,assets,col,report,NameRegistry(),key)
            check(result and not report['missing_prop_textures'],f'{name}: {report}')
            attrs,_,_,dff,collision,bounds,_,textures,_,effects=result
            shape=cv.fit_light_bounds(cv.fit_collision_bounds(collision,bounds),effects)
            (OUT/(key+'.col')).write_bytes(shape[:8]+key.encode().ljust(22,b'\0')+shape[30:])
            (OUT/(key+'.dff')).write_bytes(dff)
            if textures:(OUT/(key+'.txd')).write_bytes(renderware.txd([assets.hashes[k] for k in textures]))
            slot=next(ids)
            rows.append([name,key,slot,bool(textures)])
            info=metadata.read(model,attrs,'high')
            definitions.append(dict(id=slot,name=key,txd=key if textures else 'generic',
                                    drawDistance=float(attrs['lodDistance']),**info))
            print(rows[-1],len(dff),len(shape),flush=True)
    (OUT/'assets.json').write_text(json.dumps(rows))
    (OUT/'definitions.json').write_text(json.dumps(definitions,indent=2))

def refresh_lab_objects():
    """Append missing numeric models to the standalone lab without rebuilding other assets."""
    from tools.Build.sandbox import LAB, paths
    from tools.Assets.ide import definitions
    import tempfile
    paths()
    root = LAB / "update/gtavcs"
    index = root / "data/objects.tsv"
    ide = root / "data/maps/baxter.ide"
    img = root / "models/baxter.img"
    rows = json.loads((OUT / "assets.json").read_text())
    catalog = json.loads((OUT / "definitions.json").read_text())
    current = {int(line.split()[2]): int(line.split()[1]) for line in index.read_text().splitlines()}
    missing = []
    for name, model, slot, textured in rows:
        src = int(model[3:])
        if src in current:
            check(current[src] == slot, "existing lab model remapped")
        else:
            missing.append((name, model, slot, textured))
    if not missing:
        return
    used = {int(i) for f in (root / "data").rglob("*.ide")
            for i in re.findall(r"(?m)^\s*(\d+),", f.read_text("latin1"))}
    raw = img.read_bytes()
    magic, count = struct.unpack_from("<4sI", raw)
    check(magic == b"VER2" and 0 < count < 65536, "bad lab archive")
    members = {}
    for i in range(count):
        off, sectors, extra, name = struct.unpack_from("<IHH24s", raw, 8 + 32 * i)
        name = name.rstrip(b"\0")
        check(name not in members and not extra and (off + sectors) * 2048 <= len(raw), "bad IMG member")
        members[name] = raw[off * 2048:(off + sectors) * 2048]
    col = members[b"bxbase.col"]
    end = 0
    while col[end:end + 3] == b"COL":
        end += 8 + u32(col, end + 4)
    check(0 < end <= len(col) and not any(col[end:]), "bad script collision directory")
    col = bytearray(col[:end])
    added, slots = [], set()
    for label, model, slot, textured in missing:
        check(slot not in used and slot not in slots, "script object ID collision")
        slots.add(slot)
        added.append(f"{label} {slot} {int(model[3:])}\n")
        col.extend((OUT / (model + ".col")).read_bytes())
        for ext in ([".dff", ".txd"] if textured else [".dff"]):
            name = (model + ext).encode()
            check(name not in members, "unexpected existing script model")
            members[name] = (OUT / name.decode()).read_bytes()
    members[b"bxbase.col"] = bytes(col)
    archive = bytearray(((8 + 32 * len(members) + 2047) // 2048) * 2048)
    struct.pack_into("<4sI", archive, 0, b"VER2", len(members))
    for i, (name, data) in enumerate(members.items()):
        struct.pack_into("<IHH24s", archive, 8 + 32 * i, len(archive) // 2048, (len(data) + 2047) // 2048, 0, name)
        archive.extend(data)
        archive.extend(bytes(-len(archive) % 2048))
    models = [m for m in catalog if m["id"] in slots]
    check(len(models) == len(slots), "missing object definitions")
    with tempfile.TemporaryDirectory(dir=root) as temp:
        files = {img: archive, ide: ide.read_bytes() + definitions(models).encode("ascii"),
                 index: index.read_bytes() + "".join(added).encode("ascii")}
        for file, blob in files.items():
            (Path(temp) / file.name).write_bytes(blob)
        for file in files:
            (Path(temp) / file.name).replace(file)
    print("Installed", len(slots), "additional numeric script objects")


if __name__ == "__main__":
    refresh = "--refresh-lab" in sys.argv
    export(refresh)
    if refresh:
        refresh_lab_objects()
