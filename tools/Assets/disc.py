"""Read-only ISO and SCM scanner. Outputs private caches, never a modified disc."""
import argparse, hashlib, json, re, struct
from pathlib import Path
from contextlib import closing
ROOT = Path(__file__).resolve().parents[2]
ISO = Path(r'D:\ps2_game\Grand Theft Auto - Vice City Stories (USA).iso')
INI = Path(r'D:\gta_tools\sanny_builder\data\vcs_psp\VCSSCM.INI')
EXPECTED = "3cd356b27e6abedbcc59422840d96d31685f9de6911f9b968e544d5ce1ffdb32"
EXE = "3b43be57d60a29df35e41504d67bbf728d5ce2fc5aab6bbf928cbbc5963fe547"
SECTOR = 2048
def sha(d): return hashlib.sha256(d).hexdigest()
def u32(b, pos): return struct.unpack_from('<I', b, pos)[0]
def check(ok, msg):
    if not ok: raise ValueError(msg)

class Disc:
    def __init__(self, path, *, stream=None, size=None):
        self.path = Path(path)
        self.stream = stream
        self.size = self.path.stat().st_size if stream is None else size
        pvd=self.read(16*SECTOR,SECTOR)
        check(pvd[:7]==b'\x01CD001\x01' and pvd[128:130]==b'\0\x08', "Expected 2048-byte ISO9660 sectors")
        self.root=(u32(pvd,158)*SECTOR,u32(pvd,166))
    def read(self,start,size):
        check(start>=0 and 0<=size<=self.size-start,"Extent outside disc")
        if self.stream is not None:
            self.stream.seek(start)
            data = self.stream.read(size)
            check(len(data) == size, "Truncated archive extent")
            return data
        with self.path.open("rb") as f:
            f.seek(start)
            d=f.read(size)
            check(len(d)==size,"Truncated extent")
            return d
    def locate(self,path):
        extent=self.root
        parts=path.upper().split('/')
        for depth,part in enumerate(parts):
            check(0 < extent[1] <= (16<<20), "Invalid directory extent")
            d=self.read(*extent)
            pos=0
            while pos<len(d):
                length=d[pos]
                if length==0:
                    pos=(pos//SECTOR+1)*SECTOR
                    continue
                check(length>=34 and pos+length<=len(d) and d[pos+32]+33<=length,"Invalid directory record")
                name=d[pos+33:pos+33+d[pos+32]].split(b';')[0]
                if name.upper()==part.encode('ascii'):
                    check(bool(d[pos+25]&2)==(depth+1<len(parts)) and not d[pos+25]&128, 'Wrong entry type')
                    extent=(u32(d,pos+2)*SECTOR,u32(d,pos+10))
                    check(sum(extent)<=self.size,"Bad file extent")
                    break
                pos+=length
            else: raise ValueError("Missing ISO member: "+path)
        return extent
    def file(self,path): return self.read(*self.locate(path))

def inspect_scm(raw, *, title='vcs'):
    check(title in ('lcs', 'vcs'), 'Invalid story')
    check(len(raw)>32,"Missing SCM header")
    main,largest=struct.unpack_from('<II', raw)
    b=raw[8:]
    check(32<main<len(b) and 0<largest<=len(b)-main,'Invalid script sizes')
    def jump(ip):
        check(b[ip:ip+3]==b'\x02\x00\x06' and ip+7<main,"Bad SCM section jump")
        dest=u32(b,ip+3)
        check(ip+7<=dest<main,"SCM section out of range")
        return dest
    models=jump(0)
    table=jump(models)
    start=jump(table)
    n=u32(b,table+16)
    check(table+20+4*n==start and 7<n<4096 and u32(b,table+12)==largest,'Mission table mismatch')
    entry = b'\xa9\x03MAIN\0' if title == 'lcs' else b'\x38\x02\x0aMAIN\0'
    check(b.startswith(entry, start), 'Missing main entry')
    offsets=list(struct.unpack_from(f'<{n}I',b,table+20))+[len(b)]
    check(offsets[0]==main,'Wrong first mission offset')
    missions=[]
    for i,(a,z) in enumerate(zip(offsets,offsets[1:])):
        check(0<z-a<=largest,f'Invalid mission {i} range')
        chunk=b[a:z]
        def tag(op):
            m=re.search(re.escape(struct.pack('<HB',op,10))+rb'([A-Z0-9_]{1,15})\x00',chunk)
            return m[1].decode() if m else None
        name = tag(0x238) if title == 'vcs' else None
        if title == 'lcs' and chunk.startswith(b'\xa9\x03'):
            name = chunk[2:10].split(b'\0')[0].decode('ascii', errors='replace')
        missions.append(dict(index=i,ip=a,file_offset=a+8,size=z-a,script_name=name,
                             text_key=tag(0x33a) if title == 'vcs' else None,sha256=sha(chunk)))
    if title == 'vcs':
        check(missions[4]['script_name']=='INITPLA' and missions[7]['text_key']=='JER_A1','Unexpected launch segments')
    return dict(main_ip=start, main_size=main, largest=largest, sha256=sha(raw),
                size=len(raw), model_table=models,mission_table=table,missions=missions)

def command_table(path, *, unique=False):
    table={}
    for line in Path(path).read_text(encoding="latin1").splitlines():
        m=re.match(r'^([0-9a-fA-F]{4})=(-?\d+),(.*)',line)
        if m:
            op = int(m[1], 16)
            check(not unique or op not in table, f'Duplicate opcode {op:04X}')
            table[op] = (int(m[2]), m[3].split(';')[0].strip())
    return table

def prepare(iso=ISO,out=ROOT/'build'/'disc',ini=INI):
    disc=Disc(iso)
    check(b'SLUS_215.90' in disc.file('SYSTEM.CNF') and sha(disc.file('SLUS_215.90'))==EXE,
          'Expected VCS SLUS-21590 USA v1.00')
    offset,size=disc.locate('MAIN.SCM')
    check(size==1876562, "Unexpected MAIN.SCM length")
    raw=disc.read(offset,size)
    meta=inspect_scm(raw)
    check(meta["sha256"]==EXPECTED,"Unrecognized MAIN.SCM checksum")
    meta.update(disc="SLUS-21590 USA",offset=offset,lba=offset//SECTOR)
    commands=command_table(ini)
    check(commands.get(0x289,(0,))[0]==1 and len(commands)>1000,'Wrong Sanny opcode definitions')
    out=Path(out)
    out.mkdir(exist_ok=True,parents=True)
    # Only arities go into the runtime. No decompiled mission or edited SCM.
    arities=bytes((commands.get(i,(-2,))[0]&255) for i in range(0x800))
    (out/'arity.bin').write_bytes(arities)
    (out/'manifest.json').write_text(json.dumps(meta,indent=2),encoding='utf8')
    (out/'main.scm').write_bytes(raw)
    return meta
if __name__=='__main__':
    p=argparse.ArgumentParser()
    p.add_argument('--iso',type=Path,default=ISO)
    p.add_argument('--ini',type=Path,default=INI)
    p.add_argument('--out',type=Path,default=ROOT/'build'/'disc')
    a=p.parse_args()
    try: m=prepare(a.iso,a.out,a.ini)
    except (OSError,ValueError,struct.error) as exc: p.error(str(exc))
    print(m['disc'],m['sha256'],m['main_ip'],len(m['missions']))
    for i in [4,7]: print(m['missions'][i])
