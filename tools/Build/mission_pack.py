"""Build the small native SA Mission Pack and its independent VCS content root."""
import json, struct, shutil, zlib
from pathlib import Path

OMITTED_MAP_DIRS = frozenset(('la', 'vegas', 'sf', 'country', 'interior'))
PACK_ID=4
TITLE='Vice City Stories'
def bootstrap(thread=b'VCSBOOT', marker=b'VCS4'):
    # SA SCM headers. Empty object, streamed script and mission tables.
    # The only native thread identifies the selected title and terminates.
    out=bytearray()
    def chunk(tag,body):
        out.extend(struct.pack('<HBIB',2,1,len(out)+8+len(body),tag)+body)
    chunk(ord('s'),bytes(1024-8))
    chunk(0,struct.pack('<I24x',1))
    info=len(out)+8
    chunk(1,bytes(16))
    chunk(2,bytes(8))
    chunk(3,bytes(4))
    chunk(4,struct.pack('<II',1016,0))
    out.extend(struct.pack('<HB8s',0x3a4,9,thread))
    out.extend(struct.pack('<HBHB4sH',4,2,32,1,marker,0x4e))
    struct.pack_into('<I',out,info,len(out))
    return bytes(out)

def pack_text(title=TITLE):
    value=title.encode('ascii')+b'\0'
    key=zlib.crc32(b'MPNAME')^0xffffffff
    return struct.pack('<HH4sIII4sI',4,8,b'TKEY',8,0,key,b'TDAT',len(value))+value

def embedded_files():
    return {'SCR.SCM': bootstrap(), 'TEXT.GXT': pack_text(), 'MPACK.DAT': f'{PACK_ID}#{TITLE}#'.encode('ascii')}


def embed(path):
    code = ['#include "Installer/MissionPack.h"', 'namespace stories::install', '{']
    files = embedded_files()
    for i, data in enumerate(files.values()):
        code.append(f'    static constexpr u8 File{i}[] = {{' + ','.join(map(str, data)) + '};')
    code.append('    const tMissionPackFile MissionPackFiles[3] = {')
    for i, name in enumerate(files):
        code.append('        {"' + name + '", File' + str(i) + '},')
    path.write_text('\n'.join(code + ['    };', '}', '']), encoding='ascii')


def stream_index(src,dest,omit):
    # Read only the directory. The engine still streams model data from its
    # original IMG by sector. Invalid extensions break contiguous reads at gaps.
    with src.open('rb') as f:
        magic,count=struct.unpack('<4sI',f.read(8))
        if magic!=b'VER2' or not 1<=count<=40000: raise ValueError(src)
        buf=bytearray(f.read(32*count))
    if len(buf)!=count*32:raise ValueError('truncated image directory')
    removed=0
    for n in range(8,len(buf),32):
        name=buf[n:n+24].split(b'\0')[0].lower()
        if (src.stem.lower()=='gta_int' and name.endswith(b'.col')) or bytes(name) in omit or name.endswith((b'.ipl',b'.dat',b'.scm')) or (name.startswith(b'radar') and name.endswith(b'.txd') and name[5:6].isdigit()):
            buf[n:n+24]=b'excluded.vcs'.ljust(24,b'\0')
            removed+=1
    dest.write_bytes(struct.pack('<4sI',magic,count)+buf)
    print(src.name,'excluded',removed,'host map and script entries')


def base_list(active, placements):
    """Produce the receipt-compatible base shared by both VCS converters."""
    lines = [f'IMG UPDATE\\GTAVCS\\MODELS\\{key}.IMG' for key in ('GTA3', 'CITY', 'BAXTER', 'RADAR')]
    lines += [r'IMG DATA\PATHS\CARREC.IMG', r'IMG MODELS\CUTSCENE.IMG', 'SPLASH loadsc2',
              r'IDE UPDATE\GTAVCS\DATA\MAPS\BAXTER.IDE', r'IDE UPDATE\GTAVCS\DATA\MAPS\CITY.IDE',
              *active, r'IPL UPDATE\GTAVCS\DATA\BAXTER.ZON', 'SPLASH loadsc2',
              *['IPL UPDATE\\GTAVCS\\DATA\\MAPS\\' + name.upper() for name in placements], 'SPLASH loadsc4']
    return '\n'.join(lines) + '\n'


def story_list(base):
    entry = r'IDE UPDATE\GTAVCS\DATA\MAPS\BAXTER.IDE'
    lines = base.replace(r'IMG MODELS\CUTSCENE.IMG', r'IMG UPDATE\GTAVCS\MODELS\STORY.IMG')
    return lines.replace(entry, entry + '\n' + entry.replace('BAXTER', 'STORY'))


def verify(lab,source):
    from tools.Assets.disc import check, sha
    guest=lab/'update/gtavcs'
    pack=lab/'userfiles/MPACK'/f'MPACK{PACK_ID}'
    for name,data in [('SCR.SCM',bootstrap()),('TEXT.GXT',pack_text()),('MPACK.DAT',f'{PACK_ID}#{TITLE}#'.encode())]:
        check((pack/name).read_bytes()==data,'missing or modified VCS pack: '+name)
    for rel in ('data/gta.dat','data/default.dat','data/peds.ide','data/script/main.scm','anim/ped.ifp','data/object.dat'):
        check((source/rel).read_bytes()==(lab/rel).read_bytes(),'SA base file changed: '+rel)
    checker = lab.parent / 'check_assets.exe'
    if checker.is_file() and any('#STORIES GAME VCS' in p.read_text('latin1').splitlines()
                                 for p in (lab/'update').glob('*/data/gta.dat')):
        import subprocess
        subprocess.run([checker, '--check-package', 'VCS', lab], check=True)
        return
    maps=guest/'data/maps'
    for name in ('models/city.img','data/maps/city.ide','data/maps/city.ipl','data/maps/rooms.tsv',
                 'data/maps/shells.tsv','data/maps/enex.tsv','models/gta3.img','data/models.tsv',
                 'data/objects.tsv','data/opcodes.txt','data/default.dat','data/peds.ide','data/baxter.zon',
                 'data/water.dat','.install/host/gta3.dir','.install/host/gta_int.dir','models/gta3.dir','anim/ped.ifp','data/object.dat',
                 'models/baxter.img','data/maps/baxter.ipl','data/maps/baxter.ide','.install/retarget/jera1/actors.bin',
                 'text/lines.tsv','.install/retarget/jera1/faces/csplr.bin','.install/retarget/jera1/faces/csjerry.bin'):
        check((guest/name).is_file() and (guest/name).stat().st_size>0,'missing VCS asset: '+name)
    dat=(guest/'data/gta_vcs.dat').read_text(encoding='ascii').upper().splitlines()
    info=json.loads((maps/'index.json').read_text())
    check([r.strip() for r in dat if r.strip().startswith('IPL ')]==
          [r'IPL UPDATE\GTAVCS\DATA\BAXTER.ZON',*['IPL UPDATE\\GTAVCS\\DATA\\MAPS\\'+s.upper() for s in info['ipl']]],'unexpected world placement file')
    check(all(0<len((maps/s).read_text().splitlines())-2<=3500 for s in info['ipl']),'bad IPL length')
    # A missing or incomplete core is handled by the ASI on title selection.
    # Never require an ISO or a completed installation to enter the frontend.

def layout(guest):
    for folder in ('anim','.install/retarget/jera1/faces','.install/host','audio','audio/streams','models',
                   'data/maps','text','txd','movies'):
        (guest/folder).mkdir(parents=True,exist_ok=True)

def apply_surface_light(archive):
    """SA gets outdoor dynamic-object lighting from contact polygons.
    Converted Leeds shapes have no packed SA day/night sample. Fill only
    missing samples and keep hand-authored nonzero values intact.
    """
    import mmap
    with archive.open('r+b') as f, mmap.mmap(f.fileno(),0) as img:
        magic,count=struct.unpack_from('<4sI',img)
        if magic!=b'VER2' or 8+32*count>len(img):raise ValueError('invalid IMG directory')
        for i in range(count):
            start,size,_,name=struct.unpack_from('<IHH24s',img,8+i*32)
            if not name.split(b'\0')[0].lower().endswith(b'.col'):continue
            at,end=start*2048,(start+size)*2048
            if at<8+32*count or end>len(img):raise ValueError('invalid collision entry')
            while at+120<=end and img[at:at+4]==b'COL3':
                stop=at+8+struct.unpack_from('<I',img,at+4)[0]
                if not at+120<=stop<=end:raise ValueError('invalid collision size')
                for n,field,stride in zip(struct.unpack_from('<3H',img,at+72),(84,88,100),(20,28,8)):
                    if not n:continue
                    first=at+4+struct.unpack_from('<I',img,at+field)[0]
                    if first<at+120 or first+n*stride>stop:raise ValueError('invalid contact array')
                    samples=slice(first+stride-1,first+n*stride,stride)
                    img[samples]=img[samples].replace(b'\0',b'\x6f')
                at=stop

def install(build,lab,source):
    from tools.Assets.disc import check
    pack=lab/'userfiles/MPACK'/f'MPACK{PACK_ID}'
    guest=lab/'update/gtavcs'
    data=guest/'data'
    script=data/'script'
    pack.mkdir(parents=True,exist_ok=True)
    script.mkdir(parents=True,exist_ok=True)
    (pack/'MPACK.DAT').write_text(f'{PACK_ID}#{TITLE}#',encoding='ascii')
    (pack/'SCR.SCM').write_bytes(bootstrap())
    (pack/'TEXT.GXT').write_bytes(pack_text())
    layout(guest)
    cuts=guest/'.install/retarget/jera1'
    shutil.copyfile(build/'actors.bin',cuts/'actors.bin')
    shutil.copyfile(build/'lines.tsv',guest/'text/lines.tsv')
    scene=build/'cinematics/jera1'
    for name in ('faces/csplr.bin','faces/csjerry.bin'):
        shutil.copyfile(scene/name,cuts/name)
    info=json.loads((build/'city/index.json').read_text())
    for file in (*info['ipl'],'city.ide','city.json','rooms.tsv','enex.tsv','shells.tsv','index.json'):
        shutil.copyfile(build/'city'/file,data/'maps'/file)
    from tools.Assets.script_assets import merge_object_profiles
    shutil.copyfile(build/'city/water.dat', data/'water.dat')
    merge_object_profiles(build/'city', build/'script_assets', data/'object.dat')
    shutil.copyfile(build/'city/city.img',guest/'models/city.img')
    for name in ('city','baxter'):
        apply_surface_light(guest/'models'/(name+'.img'))
    import re
    active,omitted=[],set()
    for row in (source/'data/gta.dat').read_text().splitlines():
        if not row.startswith('IDE '):continue
        path=source/row[4:].strip()
        if path.parent.name.lower() in OMITTED_MAP_DIRS:
            omitted.update((x.lower()+b'.dff') for x in re.findall(rb'(?m)^\s*\d+\s*,\s*([^,\s]+)',path.read_bytes()))
        else:active.append(row)
    from tools.Assets import roster
    omitted.update(roster.install(guest,lab))
    for archive in ('gta3','gta_int'):
        stream_index(lab/'models'/(archive+'.img'),guest/'.install/host'/(archive+'.dir'),omitted)
    default=(source/'data/default.dat').read_bytes().replace(b'DATA\\PEDS.IDE',rb'UPDATE\GTAVCS\DATA\PEDS.IDE')
    for name in (b'DEFAULT.IDE',b'VEHICLES.IDE'):
        default=default.replace(b'DATA\\'+name,b'UPDATE\\GTAVCS\\DATA\\'+name)
    (data/'default.dat').write_bytes(default)
    # Shared engine model definitions are not world placement records.
    # SA map placements, paths, zones and script archive are deliberately absent.
    (data/'gta_vcs.dat').write_text(base_list(active, info['ipl']), 'ascii')
    (data/'baxter.zon').write_text('zone\nVCS, 3, -3000, -3000, -500, 3000, 3000, 500, 1, UNUSED\nBAXTER, 0, -3000, -3000, -500, 3000, 3000, 500, 1, BAXTER\nend\n',encoding='ascii')

    for rel in ('data/gta.dat','data/peds.ide','data/script/main.scm','data/object.dat','anim/ped.ifp'):
        if (lab/rel).read_bytes()!=(source/rel).read_bytes():
            shutil.copyfile(source/rel,lab/rel)
    print('Installed MPACK4 VCSBOOT, native SA campaign files unchanged')
