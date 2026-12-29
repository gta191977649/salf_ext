"""Index and convert streamable PS2 characters, vehicles and weapons."""
import collections,json,math,re,struct,sys,subprocess,concurrent.futures
from pathlib import Path
from tools.Assets.player_assets import ROOT,DEFAULT_ISO,load_disc,canonical_txd,sha,require
if not getattr(sys, 'frozen', False):
    sys.path[:0] = ['D:/dev/MTA-VCS/tools', 'D:/dev/mta_map_tools']
import vcs_model_assets as rw
if not getattr(sys, 'frozen', False):
    import import_vcs_traffic as traffic
from ps2 import GameData,u32
from modelnames import model_hash
from vcs_traffic_animations import convert_locomotion as read_locomotion
from tools.Assets import ped_skeleton
from tools.Assets.ped_skeleton import anim_records
from tools.Build.sandbox import SOURCE
OUT=ROOT/'build/roster'
RAW=OUT/'converted'
if not getattr(sys, 'frozen', False):
    VEH=traffic.MODEL_RESOURCE/'src/vehicle'
KINDS={4:'weapon',6:'vehicle',7:'ped'}
def sources(iso=DEFAULT_ISO):
    disc=load_disc(iso,False)
    g=GameData(disc)
    raw=g.data
    RAW.mkdir(exist_ok=True,parents=True)
    (RAW/'game.dat').write_bytes(raw)
    converter=ROOT/'build/player/vcsconv.exe'
    work={}
    members={}
    with (disc/'GTA3PS2.IMG').open('rb') as f:
        for i in range(g.model_count):
            p=g.model(i)
            if not p or raw[p+16] not in KINDS:continue
            kind=KINDS[raw[p+16]]
            slot=struct.unpack_from('<h',raw,p+30)[0]
            tx=u32(raw,g.stream+8)+slot
            blob=g.stream_asset(f,i)
            if not blob:
                require(i in (15,369),'unexpected missing model')
                continue
            require(blob[:4]==b'ldm\0','model signature')
            # These two oversized records are not supported by this converter.
            if i not in (143,365):work[f'm{i}.mdl']=blob
            tex=g.stream_asset(f,tx) if slot>=0 else b''
            if tex:
                require(tex[:4]==b'xet\0','texture signature')
                work[f't{tx}.tex']=tex
            members[i]=dict(id=i,kind=kind,hash=u32(raw,p+8),tx=tx if tex else None,
                group=u32(raw,p+48) if kind=='ped' else None,sourceSHA256=sha(blob))
    def job(item):
        name,blob=item
        result=Path(name).with_suffix('.dff' if name.endswith('.mdl') else '.txd')
        target=RAW/result
        digest=sha(blob+converterKey)
        cache=target.with_suffix('.sha')
        source=RAW/name
        if (target.is_file() and cache.is_file() and source.is_file() and
                source.read_bytes()==blob and cache.read_text()==digest+' '+sha(target.read_bytes())):
            return
        source.write_bytes(blob)
        # A failed exporter must never leave a previous mesh eligible for this run.
        pending=target.with_suffix('.new'+result.suffix)
        pending.unlink(missing_ok=True)
        try:
            proc=subprocess.run([str(converter),'-v','36003','-g','game.dat',name,pending.name],
                                cwd=RAW,capture_output=True,timeout=45)
            require(not proc.returncode and pending.is_file(),f'Converter failed for {name}: {proc.stderr[-160:]}')
            data=pending.read_bytes()
            require(len(data)>=12 and u32(data,0)==(16 if result.suffix=='.dff' else 22)
                    and 0<u32(data,4)<=len(data)-12,f'Invalid converter output for {name}')
            pending.replace(target)
            cache.write_text(digest+' '+sha(data))
        finally:
            pending.unlink(missing_ok=True)
    converterKey=('36003:'+sha(converter.read_bytes())+':'+sha(raw)).encode()
    with concurrent.futures.ThreadPoolExecutor(max_workers=5) as pool:
        for _ in pool.map(job,work.items()):
            pass
    print('sources',collections.Counter(m['kind'] for m in members.values()),flush=True)
    return g,disc,members

# host slot, optional host definition to inherit when class differs
EXTRA={170:568,173:(501,469),178:481,179:(509,481),185:(590,452),186:560,187:451,
       188:548,189:563,190:(581,523),193:598,199:401,202:(448,462),204:597,207:596,
       208:571,215:452,218:433,231:(586,463),233:(606,473),248:484,249:(607,484),
       252:521,254:533,256:603,257:446,264:(608,446),265:518,267:535,269:505,
       273:402,274:426}
WEAPONS={330:330,331:331,332:321,333:333,334:334,335:335,336:336,337:337,338:338,339:326,
         340:339,341:341,342:342,343:343,344:344,345:345,346:346,347:348,348:355,
         349:349,350:351,351:350,352:356,353:372,354:352,355:347,356:353,357:358,
         358:357,359:359,360:361,361:360,362:362,363:364,364:367,366:322,367:323,368:363}
def movement_names(raw):
    """Bind PEDS.IDE by the PS2 movement style name, independent of SA slot order."""
    from tools.Assets.animation_styles import associations
    rows = associations(raw)
    slots = collections.defaultdict(set)
    for row in rows:
        slots[row.group].add(row.action)
    return {row.group: row.style.lower() for row in rows if set(range(2, 7)) <= slots[row.group]}


def movement_files(raw):
    # The ninth PEDS.IDE field streams the IFP independently of the sixth
    # field's movement style. SA's resident ped block uses the man entry.
    from tools.Assets.animation_styles import associations
    return {r.group: movement_file(r.block) for r in associations(raw)}


def movement_file(block):
    return 'man' if block.lower() == 'ped' else block.lower()


def movement_name(model, styles):
    name = styles.get(model['group'])
    require(name is not None, f"Missing movement style for PS2 model {model['id']}")
    return name


def clump(path):
    b=path.read_bytes()
    return b[:12+u32(b,4)]
def txds(m):
    if not m['tx']:return {}
    return rw.native_textures((RAW/f"t{m['tx']}.txd").read_bytes())
def vehicle(m,shared,wheels,game):
    from tools.Assets.vehicle_rw import FrameList,wheel_rig,articulated_rig,scaled_wheel
    key=m['name']
    tx='sabret' if key=='sabretb' else key
    body=clump(VEH/(key+'.dff'))
    require(b'COL' in body and u32(body,0)==16,'vehicle collision '+key)
    t=rw.native_textures(clump(VEH/(tx+'.txd')))
    source=txds(m)
    ps=clump(RAW/f"m{m['id']}.dff")
    if m['chassis']==0:
        geometry,textures=wheels[m['wheelId']]
        mesh=scaled_wheel(geometry,m['wheelScale'][0])
        rig=wheel_rig(ps,body,mesh,game,m['id'])
        if rig:
            source.update(textures)
            m['wheelMeshSHA256']=sha(mesh)
    else:
        rig=articulated_rig(ps,body)
    if rig and not rw.vehicle_material_textures(rig)-source.keys()-shared.keys()-t.keys():
        source.update({k:v for k,v in t.items() if k not in source and k in rw.vehicle_material_textures(rig)})
        body,t=rig,source.copy()
        m['geometry']='disc'
        m['meshSHA256']=sha(ps)
    else:
        m.pop('wheelMeshSHA256',None)
        m['geometry']='compatibility'
    refs=rw.vehicle_material_textures(body)
    for name in sorted(refs-t.keys()):
        if name in shared:t[name]=shared[name]
        elif name in source:t[name]=source[name]
    missing=refs-t.keys()-{'vehiclelights128','vehiclelightson128','vortex128x64'}
    require(not missing,f'Vehicle {key} has missing textures: {sorted(missing)}')
    frames=FrameList(body)
    require(frames.names.count('ped_frontseat')==1 and frames.names.count('ped_backseat')<=1,
            f'Invalid seat bindings for {key}')
    seat=struct.unpack_from('<3f',frames.records[frames.names.index('ped_frontseat')],36)
    require(any(seat) and all(math.isfinite(x) and abs(x)<100 for x in seat), f'Invalid driver position for {key}')
    return body,t
def convert_locomotion(data, archive, table, peds, source=SOURCE):
    bank, groups = read_locomotion(data, archive, table, peds)
    target = ped_skeleton.neutral((source/'anim/ped.ifp').read_bytes())
    return ped_skeleton.retarget_bank(bank, target), groups

def locomotion(g, disc, peds, source=SOURCE, output=OUT):
    OUT, SOURCE = output, source
    bank, groups = convert_locomotion(g.data, disc/'GTA3PS2.IMG', g.model_table, peds, source)
    (OUT/'moves.ifp').write_bytes(bank)
    (OUT/'moves.txt').write_bytes(groups)
    # Keep all SA animation indices and track names. Swap only matching
    # locomotion sequences. Vehicle mounts and weapon actions still use SA.
    src=(SOURCE/'anim/ped.ifp').read_bytes()
    repl={n.removeprefix('ped_'):body[24:] for n,body in anim_records(bank)}
    target=bytearray(src[:36])
    used=[]
    for name,record in anim_records(src):
        if name in repl:
            record=record[:24]+repl[name]
            used.append(name)
        target.extend(record)
    struct.pack_into('<I',target,4,len(target)-8)
    require({'walk_civi','run_player','walk_player','idle_stance'}<=set(used),'missing core movement')
    (OUT/'ped.ifp').write_bytes(target)
    return used
def make(iso=DEFAULT_ISO):
    import renderware
    g,disc,members=sources(iso)
    raw=g.data
    pal=u32(raw,0x90)
    templates={model_hash(p.stem):p.stem.lower() for p in VEH.glob('*.dff')}
    templates[model_hash('pheonix')]='phoenix'
    vehicles={m['originalId']:m['model'] for m in traffic.read_vehicle_bindings(raw,traffic.MODEL_RESOURCE)[0]}
    vehicles.update(EXTRA)
    vehicles[next(i for i in vehicles if members[i]['hash']==model_hash('ammotruk'))]=(578,433)
    shared=rw.native_textures((VEH/'vehshare.txd').read_bytes())
    prop=rw.native_textures(clump(VEH/'speeder.txd'))['vcs_boatfin']
    for name,tex in [('speeder86prop',prop),('tablica',shared['backplate'])]:
        shared[name]=tex[:32]+name.encode('ascii').ljust(32,b'\0')+tex[64:]
    for key in ['cuban','pony','barracks']:
        for name,data in rw.native_textures((VEH/(key+'.txd')).read_bytes()).items():shared.setdefault(name,data)
    for entry in re.finditer(rb'xv_[a-z0-9_]+\0',raw):
        name=entry.group()[:-1].decode('ascii')
        shared[name]=rw.vehicle_native_raster(raw,name,entry.start()-16)
    ped_slots=iter(i for i in map(int,re.findall(rb'(?m)^(\d+),',(SOURCE/'data/peds.ide').read_bytes())) if 20<=i<260)
    fixed={0:9,11:14,135:15,151:16}
    assets={}
    wheels={}
    slots=set()
    for i,m in sorted(members.items()):
        k=m['kind']
        if i in (143,365,279,280):
            m['pending']='unsupported source record' if i in (143,365) else 'needs flight chassis'
            continue
        if k=='ped':
            if i in fixed:m['sa']=fixed[i];continue
            m['sa']=next(ped_slots)
            p=g.model(i)
            body=rw.adapt_pedestrian((RAW/f'm{i}.dff').read_bytes(),f'p{i}',raw[p:p+0xfc],raw[pal:pal+720])
            t=txds(m)
        elif k=='weapon':
            m['sa']=WEAPONS[i]
            body=(RAW/f'm{i}.dff').read_bytes()
            t=txds(m)
        else:
            v=vehicles[i]
            m['sa'],m['parent']=v if isinstance(v,tuple) else (v,v)
            m['name']=templates[m['hash']]
            p=g.model(i)
            m['chassis']=u32(raw,p+84)
            m['wheelScale']=list(struct.unpack_from('<2f',raw,p+88))
            m['gameName']=raw[p+0x158:p+0x160].split(b'\0',1)[0].decode('ascii')
            m['frequency']=raw[p+0x272]
            m['vehicleClass']=raw[p+0x275]
            if m['chassis']==0:
                from tools.Assets.vehicle_rw import resident_wheel
                wheel,=struct.unpack_from('<h',raw,p+0x270)
                require(0 < wheel < g.model_count, 'Invalid shared wheel ID')
                m['wheelId']=wheel
                if wheel not in wheels:
                    wheels[wheel]=resident_wheel(g,wheel,ROOT/'build/player/vcsconv.exe',RAW)
            body,t=vehicle(m,shared,wheels,g)
        require(m['sa'] not in slots,'duplicate slot '+str((i,m['sa'])))
        slots.add(m['sa'])
        name=m['stream']='vcs'+str(i)
        assets[name+'.dff']=body
        assets[name+'.txd']=rw.build_texture_dictionary(t,b'\x02\0')
    styles = movement_names(raw)
    files = movement_files(raw)
    for model in members.values():
        if model['kind'] == 'ped' and 'stream' in model:
            model['moveStyle'] = movement_name(model, styles)
            model['moveFile'] = files[model['group']]
    clips=locomotion(g,disc,[i for i in members if members[i]['kind']=='ped'])
    renderware.img(OUT/'roster.img',sorted(assets.items()))
    manifest={'models':list(members.values()),'clips':clips,'empty':[15,369]}
    (OUT/'roster.json').write_text(json.dumps(manifest,indent=2))
    print('bound',collections.Counter(m['kind'] for m in members.values() if 'sa' in m),'clips',len(clips))
    print('missing textures',[(i,m['missingTextures']) for i,m in members.items() if 'missingTextures'in m])
if __name__=='__main__':make()

def bind_weapon_icons(img, default_ide):
    """Expose the PS2 HUD raster to CHud::DrawWeaponIcon under its native SA lookup key."""
    names = {}
    for line in default_ide.splitlines():
        row = [field.strip().lower() for field in line.split(',')]
        if len(row) >= 3 and row[0].isdigit() and re.fullmatch(r'vcs[0-9]+',row[2]):
            names[(row[2]+'.txd').encode()] = row[1]+'icon'
    count = u32(img,4)
    require(img[:4]==b'VER2' and 0<count<65536,'weapon archive directory')
    out = bytearray(img[:((8+32*count+2047)//2048)*2048])
    for i in range(count):
        at = 8+32*i
        sector,size,packed,raw = struct.unpack_from('<IHH24s',img,at)
        require(not packed and size and (sector+size)*2048<=len(img),'bad roster archive entry')
        data = bytes(img[sector*2048:(sector+size)*2048])
        name = names.pop(raw.split(b'\0')[0].lower(),None)
        if name:
            require(u32(data,0)==22,'weapon dictionary')
            textures = rw.native_textures(data)
            if textures:
                # In the USA weapon dictionaries the first texture is the HUD art.
                # Preserve the original entry in case the mesh or a mod references it.
                icon = next(iter(textures.values()))
                require(struct.unpack_from('<HH',icon,104)==(64,64),'unexpected weapon icon '+name)
                require(len(name)<32,'weapon icon name')
                textures[name] = icon[:32]+name.encode().ljust(32,b'\0')+icon[64:]
                data = rw.build_texture_dictionary(textures,data[26:28])
        struct.pack_into('<IH',out,at,len(out)//2048,(len(data)+2047)//2048)
        out.extend(data)
        out.extend(bytes(-len(out)%2048))
    require(not names,'missing weapon dictionaries')
    return out


def install(guest,lab):
    import shutil
    data=guest/'data'
    models=json.loads((OUT/'roster.json').read_text())['models']
    # Earlier lab rosters omitted names. The complete script catalog
    # contains the same source styles and does not require the disc.
    styles, files = {}, {}
    if any(m['kind'] == 'ped' and 'stream' in m and not (m.get('moveStyle') and m.get('moveFile')) for m in models):
        for line in (data/'vcposes.tsv').read_text(encoding='ascii').splitlines():
            fields = line.split()
            if len(fields) == 8:
                styles[int(fields[0])] = fields[4].lower()
                files[int(fields[0])] = movement_file(fields[5])
    # Leave the stock campaign, vehicle and weapon definitions untouched.
    renamed={}
    pattern=re.compile(r'(?m)^(\d+),[^\r\n]+')
    for filename,kind in [('peds.ide','ped'),('vehicles.ide','vehicle'),('default.ide','weapon')]:
        original=(data if kind=='ped' else SOURCE/'data')/filename
        text=original.read_text('latin1')
        rows={int(a[1]):a[0] for a in pattern.finditer(text)}
        replacements={}
        for m in models:
            if not m.get('stream') or m['kind']!=kind:continue
            host,name=m['sa'],m['stream']
            require(host in rows,f'absent host {host}')
            if kind=='ped':
                group=m.get('moveStyle') or movement_name(m, styles)
                anim_file=m.get('moveFile') or files[m['group']]
                row=f'{host}, {name}, {name}, CIVMALE, STAT_SENSIBLE_GUY, {group}, 0, 0, {anim_file}, 1,4, PED_TYPE_GEN, VOICE_GEN_MALE01, VOICE_GEN_MALE01'
            else:
                base=re.split(r'[,\s]+',rows[m.get('parent',host)].strip())
                model=re.split(r'[,\s]+',rows[host])[1].lower()
                renamed[(name+'.dff').encode()]=(model+'.dff').encode()
                base[0:3]=[str(host),model,name]
                if kind=='vehicle' and 'gameName' in m:
                    classes=('normal','poorfamily','richfamily','executive','worker','big','taxi','moped',
                             'motorbike','leisureboat','workerboat','leisureboat','leisureboat')
                    base[5]=m['gameName']
                    group=m['vehicleClass']
                    base[7]=classes[group] if group<len(classes) else 'ignore'
                    base[8]=str(m['frequency'])
                if m.get('geometry')=='disc' and base[3] in ('car','bike'):
                    base[12:14]=[format(s,'.5g') for s in m['wheelScale']]
                row=','.join(base)
            replacements[host]=row
        text=pattern.sub(lambda a:replacements.get(int(a[1]),a[0]),text)
        (data/filename).write_text(text,encoding='latin1')
    (data/'models.tsv').write_text(''.join(f"{m['id']} {m['sa']} {m['kind']}\n" for m in models if 'sa' in m),encoding='ascii')
    img=bytearray((OUT/'roster.img').read_bytes())
    for pos in range(16,16+32*u32(img,4),32):
        key=bytes(img[pos:pos+24]).split(b'\0')[0]
        if key in renamed:img[pos:pos+24]=renamed[key].ljust(24,b'\0')
    img=bind_weapon_icons(img,(data/'default.ide').read_text('latin1'))
    ped_skeleton.retarget_roster(img, models, ped_skeleton.neutral((SOURCE/'anim/ped.ifp').read_bytes()))
    # Keep SA's embedded directory for the engine. VC tools can also read
    # the same sectors via a separate directory with 32-bit lengths.
    directory=bytearray()
    for at,length,packed,name in struct.iter_unpack('<IHH24s',img[8:8+32*u32(img,4)]):
        if packed or not length or (at+length)*2048>len(img):
            raise ValueError('invalid vehicle, weapon or character entry')
        directory+=struct.pack('<II24s',at,length,name)
    (guest/'models/gta3.img').write_bytes(img)
    (guest/'models/gta3.dir').write_bytes(directory)
    shutil.copyfile(OUT/'ped.ifp',guest/'anim/ped.ifp')
    return set(renamed.values())
