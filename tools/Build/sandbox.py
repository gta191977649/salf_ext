"""Prepare only the standalone lab; never edit the source installation."""
import argparse, json, hashlib, os, re, shutil, struct, sys, subprocess
from pathlib import Path
from tools.Assets.disc import ISO, ROOT, sha, check
SOURCE=Path('D:/Game/gtasa_clean')
BUILD=ROOT/'build'
LAB=BUILD/'sandbox'
OFFICE_MODELS = {17:'csplr',18:'csjerry',19:'cs_swivchair',
            19081:'cs_cigar',19082:'cs_phone',19083:'cs_receiver',19084:'cs_plasticchair'}
IMAGE='SALF-STORIES.exe'
EXPECTED='7aa540973455921444362ee9934cf33828c537bb81fc296e7693f41cdb6fde8f'
SALF='41fb85518cf8ad4e24974015d9cab1308cb6ab6d1109e098b1e414e408012c9f'
def paths():
    check(ROOT.resolve()==Path('D:/dev/salf_ext'),"Host path is locked to the approved workspace")
    check(LAB.resolve()==LAB and LAB.resolve()!=SOURCE.resolve(),'unexpected lab target')
    if LAB.exists():
        for path in LAB.rglob('*'):
            check(not path.is_symlink() and not path.is_junction() and (not path.is_file() or path.stat().st_nlink==1),f'unsafe link: {path}')
    check(sha((SOURCE/'gta_sa.exe').read_bytes())==EXPECTED,'wrong game build')
    check(sha((SOURCE/'scripts/SALF.asi').read_bytes())==SALF,'wrong SALF build')
def baseline():
    roots={'original-files.json':SOURCE,'original-saves.json':Path.home()/'Documents/GTA San Andreas User Files'}
    for file,folder in roots.items():
        dest=BUILD/file
        if dest.exists():continue
        check(folder.is_dir(),f'missing source {folder}')
        records=[]
        for src in sorted(folder.rglob('*')):
            if src.is_file():
                with src.open('rb') as f:
                    records.append(dict(Algorithm='SHA256',Hash=hashlib.file_digest(f,'sha256').hexdigest().upper(),Path=str(src)))
        with dest.open('x',encoding='utf8') as f: json.dump(records,f,indent=2)
def prepare():
    paths()
    baseline()
    if not (LAB/'data/script/main.scm').is_file():
        check(not LAB.exists() or not any(LAB.iterdir()),'incomplete sandbox; check it before continuing')
        shutil.copytree(SOURCE,LAB,ignore=shutil.ignore_patterns('movies','gta_sa.exe','*.bak'))
    (LAB/'userfiles').mkdir(exist_ok=True)
    if not (LAB/IMAGE).exists(): shutil.copyfile(SOURCE/'gta_sa.exe',LAB/IMAGE)
    check(sha((LAB/IMAGE).read_bytes())==EXPECTED and sha((LAB/'scripts/SALF.asi').read_bytes())==SALF,'unexpected lab build')
    # Do not let a second executable start the lab without the private profile.
    if (LAB/'gta_sa.exe').is_file():
        check(sha((LAB/'gta_sa.exe').read_bytes())==EXPECTED,'unexpected second executable')
        (LAB/'gta_sa.exe').rename(BUILD/'original-test-exe.bak')
    if (LAB/'movies').is_dir(): (LAB/'movies').rename(BUILD/'host-titles')
    cfg=Path('scripts/III.VC.SA.WindowedMode.ini')
    s=(SOURCE/cfg).read_text()
    for key,value in dict(autoPause=0,maximized=0,positionX=-1,positionY=-1,resolutionX=800,resolutionY=600).items():
        s=re.sub('^'+key+r'=-?\d+',key+'='+str(value),s,flags=re.M)
    (LAB/cfg).write_text(s)
    install_window_class()
    install_world()
    from tools.Build import mission_pack
    mission_pack.install(BUILD,LAB,SOURCE)


def install_window_class():
    # WindowedMode looks up the application class by name, not by process.
    wm=Path('scripts/III.VC.SA.WindowedMode.asi')
    raw=(SOURCE/wm).read_bytes()
    key=b'Grand theft auto San Andreas\0'
    check(raw.count(key)==1,'unknown window plugin')
    name = b'SALF STORIES Lab\0'
    check(len(name) <= len(key), 'sandbox window class too long')
    target = raw.replace(key, name.ljust(len(key), b'\0'))
    dest = LAB / wm
    if dest.is_file():
        existing = dest.read_bytes()
        if existing == target:
            return
        legacy = raw.replace(key, b'SALF VCS Single Player Lab'.ljust(len(key), b'\0'))
        check(existing in (raw, legacy), 'unexpected WindowedMode plugin in sandbox')
    dest.write_bytes(target)


def office_collision(data):
    # PS2 swaps the external barracks and the office. SA may still query an
    # interior COL box when the camera has already returned to area zero.
    # The office is only a motion-controlled set. Retain culling bounds but
    # leave all actual outdoor contacts to the original bx1518 and bx1513.
    out=bytearray()
    at=0
    matches=0
    while at<len(data):
        head,size,name=struct.unpack_from('<4sI22s',data,at)
        end=at+8+size
        check(head==b'COL3' and size>=112 and end<=len(data),'bad COL3 directory')
        if name.partition(b'\0')[0]==b'bx6466':
            check(struct.unpack_from('<HHH',data,at+72)==(0,6,0),'unexpected office shape')
            out+=struct.pack('<4sI',head,112)+data[at+8:at+72]+bytes(48)
            matches+=1
        else:
            out+=data[at:end]
        at=end
    check(matches==1,'office collision not unique')
    return out

def map_objects():
    from tools.Assets.ide import TWO_SIDED, definitions
    models=json.loads((BUILD/'player/baxter.json').read_text())['models']
    for mid in OFFICE_MODELS:
        if mid>=100:
            key=f'office{mid}'
            models.append(dict(id=mid,name=key,txd=key,drawDistance=100,flags=TWO_SIDED,hours=None))
    models.extend(json.loads((BUILD/'script_assets/definitions.json').read_text()))
    return definitions(models)

def install_world():
    dest=LAB/'update/gtavcs'
    from tools.Build import mission_pack
    mission_pack.layout(dest)
    src=BUILD/'player'
    shutil.copyfile(src/'baxter.ipl',dest/'data/maps/baxter.ipl')
    # Match a full SA ped slot. Preserve model 0's special clothes machinery.
    s=(SOURCE/'data/peds.ide').read_bytes()
    s,n=re.subn(rb'(?im)^9,\s*BFORI,\s*BFORI,.*?(?=\r?$)',b'9, vcvic, vcvic, CIVMALE, STAT_SENSIBLE_GUY, man, 0, 0, man, 1,4, PED_TYPE_GEN, VOICE_GEN_MALE01, VOICE_GEN_MALE01',s)
    check(n==1,'ped slot unavailable')
    actors={14:'vcarmy',15:'vcjerry',16:'vcsarge'}
    for mid,name in actors.items():
        line=f'{mid}, {name}, {name}, CIVMALE, STAT_SENSIBLE_GUY, man, 0, 0, man, 1,4, PED_TYPE_GEN, VOICE_GEN_MALE01, VOICE_GEN_MALE01'
        s,n=re.subn(rb'(?im)^'+str(mid).encode()+rb',.*?(?=\r?$)',line.encode(),s)
        check(n==1,'cast slot unavailable')
    scene=BUILD/'cinematics/jera1'
    office = OFFICE_MODELS
    for mid,clip in office.items():
        name=f'office{mid}'
        if mid<100:
            line=f'{mid}, {name}, {name}, CIVMALE, STAT_SENSIBLE_GUY, man, 0, 0, man, 1,4, PED_TYPE_GEN, VOICE_GEN_MALE01, VOICE_GEN_MALE01'
            s,n=re.subn(rb'(?im)^'+str(mid).encode()+rb',.*?(?=\r?$)',line.encode(),s)
            check(n==1,'office slot unavailable')
    objects=BUILD/'script_assets'
    rows=json.loads((objects/'assets.json').read_text())
    (dest/'data/objects.tsv').write_text(''.join(f'{name} {slot} {int(key[3:])}\n' for name,key,slot,txd in rows))
    (dest/'data/maps/baxter.ide').write_text(map_objects(),encoding='ascii')
    (dest/'data/peds.ide').write_bytes(s)
    original=(src/'baxter.img').read_bytes()
    count=struct.unpack_from('<I',original,4)[0]
    check(original[:4]==b'VER2' and count<1000,'bad world img')
    contents={}
    for i in range(count):
        a,n,r,name=struct.unpack_from('<IHH24s',original,8+i*32)
        check(not r and (a+n)*2048<=len(original),'malformed img entry')
        contents[name.rstrip(b'\0')]=original[a*2048:(a+n)*2048]
    for ext in ('dff','txd'):
        contents[('vcvic.'+ext).encode()]=(src/('victor.'+ext)).read_bytes()
        for name in actors.values():
            member=name+'.'+ext
            contents[member.encode()]=(src/member).read_bytes()
        for mid,clip in office.items():
            folder='faces' if mid in (17,18) and ext=='dff' else 'models'
            contents[f'office{mid}.{ext}'.encode()]=(scene/folder/f'{clip}.{ext}').read_bytes()
    # Only gameplay skins share the host PED.IFP. The office uses its own
    # authored pose bank and the independent facial deformation cache.
    if 'D:/dev/MTA-VCS/tools' not in sys.path:
        sys.path.insert(0, 'D:/dev/MTA-VCS/tools')
    from tools.Assets import ped_skeleton
    target = ped_skeleton.neutral((SOURCE/'anim/ped.ifp').read_bytes())
    for name in ('vcvic', *actors.values()):
        key = (name + '.dff').encode()
        contents[key] = ped_skeleton.retarget_model(contents[key], target)
    # SA requires bounds even on scripted, collision-disabled props.
    bounds=office_collision((src/'baxter.col').read_bytes())
    for mid in office:
        if mid>100:
            bounds+=struct.pack('<4sI22sH10f48x',b'COL3',112,f'office{mid}'.encode(),0,-1,-1,-1,1,1,1,0,0,0,1.74)
    for name,key,slot,txd in rows:
        bounds+=(objects/(key+'.col')).read_bytes()
        for ext in (['.dff','.txd'] if txd else ['.dff']):
            contents[(key+ext).encode()]=(objects/(key+ext)).read_bytes()
    contents[b'bxbase.col']=bytes(bounds)
    # Empty valid path sectors stop the host from requesting SA's road graph.
    for n in range(64):
        contents[f'nodes{n}.dat'.encode()]=bytes(20)
    from tools.Assets import media
    media.index(dest/'data')
    shutil.copyfile(src/'vcposes.tsv',dest/'data/vcposes.tsv')
    contents[b'vcposes.ifp']=(src/'vcposes.ifp').read_bytes()
    contents[b'vcoffice.ifp']=office_tracks(scene,office)
    img=bytearray(2048*((8+32*len(contents)+2047)//2048))
    struct.pack_into('<4sI',img,0,b'VER2',len(contents))
    for i,(name,blob) in enumerate(contents.items()):
        struct.pack_into('<IHH24s',img,8+i*32,len(img)//2048,(len(blob)+2047)//2048,0,name)
        img+=blob
        img+=bytes(-len(img)%2048)
    (dest/'models/baxter.img').write_bytes(img)
    print('Staged',len(contents),'IMG members at original VCS coordinates')
def office_tracks(scene, office, workdir=BUILD):
    import numpy as np
    if 'D:/dev/MTA-VCS/tools' not in sys.path:
        sys.path.insert(0, 'D:/dev/MTA-VCS/tools')
    from check_cutscene_native import roots,read_ifp,read_dff
    j=json.loads((scene/'scene.json').read_text())
    samples=j['samples']
    tracks=roots(scene/'roots.bin')
    anim=read_ifp(scene/'actors.ifp')
    timing=np.arange(samples)*120/j['fps']
    bank=bytearray(struct.pack('<24sI',b'vcoffice',3))
    positions=bytearray(struct.pack('<4sII',b'ACT2',samples,len(office)))
    for mid,clip in office.items():
        times,keys=tracks[clip]
        keys=keys.astype(float)
        for k in range(1,len(keys)):
            if np.dot(keys[k,:4],keys[k-1,:4])<0:keys[k,:4]*=-1
        curve=np.column_stack([np.interp(timing,times,col) for col in keys.T])
        curve[:,4:]+=j['offset']
        curve[:,:4]/=np.linalg.norm(curve[:,:4],axis=1,keepdims=True)
        x,y,z,w=curve[:,:4].T
        r=np.degrees(np.column_stack([np.arctan2(2*(w*x+y*z),1-2*(x*x+y*y)),
            np.arcsin(np.clip(2*(w*y-z*x),-1,1)),np.arctan2(2*(w*z+x*y),1-2*(y*y+z*z))]))
        duration=max(int(keys[-1,4]) for keys in anim[clip].values())
        positions+=struct.pack('<I16sI',mid,clip.encode(),duration)+np.column_stack([curve[:,4:],r]).astype('<f4').tobytes()
        if mid>100:continue
        tags=read_dff(scene/'models'/f'{clip}.dff','ped')
        # Keep only real hierarchy tags. SA does not need the MTA padding.
        rows={tag:s for tag,s in anim[clip].items() if tag in tags}
        check(len(rows)==32,'unsupported actor skeleton')
        bank+=struct.pack('<24sIII',clip.encode(),len(rows),sum(s.nbytes for s in rows.values()),1)
        for tag,s in rows.items():
            bank+=struct.pack('<24sIII',f'bone_{tag}'.encode(),4 if s.shape[1]==8 else 3,len(s),tag)+s.tobytes()
    (workdir/'actors.bin').write_bytes(positions)
    lines=json.loads((scene/'exterior/bindings.json').read_text())
    (workdir/'lines.tsv').write_text(''.join(i['key']+'\t'+i['text']+'\n' for i in lines),encoding='utf8')
    return struct.pack('<4sI',b'ANP3',len(bank))+bank

def verify():
    changes=[]
    for file in ('original-saves.json','original-files.json'):
        data=json.loads((BUILD/file).read_text(encoding='utf-8-sig'))
        same=0
        for record in data:
            src=Path(record['Path'])
            if src.is_file():
                with src.open('rb') as fh:hashvalue=hashlib.file_digest(fh,'sha256').hexdigest().upper()
                if hashvalue==record['Hash']:
                    same+=1
                    continue
            changes.append(str(src))
            print('DIFF',src,src.stat().st_mtime if src.exists() else 'missing',flush=True)
        print(file,same,'of',len(data),'unchanged',flush=True)
    if changes:raise SystemExit('Differences from the original snapshot. No files were restored.')
if __name__=='__main__':
    if '--verify' in sys.argv: verify()
    elif any(option in sys.argv for option in ('--check', '--check-host', '--install-iso')):
        paths()
        check(sha((LAB/IMAGE).read_bytes()) == EXPECTED and sha((LAB/'scripts/SALF.asi').read_bytes()) == SALF,
              'Unexpected sandbox host')
        for rel in ('data/gta.dat', 'data/default.dat', 'data/peds.ide', 'data/script/main.scm',
                    'anim/ped.ifp', 'data/object.dat'):
            check((LAB / rel).read_bytes() == (SOURCE / rel).read_bytes(), 'SA base file changed: ' + rel)
        if '--install-iso' in sys.argv:
            check(ISO.is_file(), f'Missing development disc {ISO}')
            root = LAB / 'update/gtavcs'
            root.mkdir(exist_ok=True, parents=True)
            print(f'Development ISO {ISO}', flush=True)
            subprocess.run([BUILD / 'check_assets.exe', '--upgrade-lab', ISO], cwd=ROOT, check=True)
        elif '--check' in sys.argv:
            from tools.Build import mission_pack
            mission_pack.verify(LAB, SOURCE)
    else: prepare()
