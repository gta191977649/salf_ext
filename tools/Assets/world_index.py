"""Compile the PS2 world catalog to native SA placements, tier links and object profiles."""
from collections import Counter,defaultdict
import math,json,re,xml.etree.ElementTree as ET
from pathlib import Path
from tools.Assets.disc import check,ROOT
from tools.Build.sandbox import SOURCE

OUT=ROOT/'build/city'
ROUTES=Path('D:/dev/MTA-VCS/mods/deathmatch/resources/[vcs]/vcs/portals.xml')
def assign_lods(rows):
    by_model=defaultdict(list)
    far=set()
    for i,p in enumerate(rows):
        if p['tier'] not in ('lod','superlod') and not (p['tier']=='underwater' and p['related'] and p['related']!=p['model']):continue
        far.add(i)
        for key in {p['model'],p['related']}-{None}:
            by_model[p['dim'],key].append(i)
    groups=defaultdict(list)
    for i,p in enumerate(rows):
        p['parent']=-1
        if i in far or p['objectData']>=0 or p['root']:continue
        candidates=set()
        for k in (p['model'],p['related']):
            if k is not None:candidates.update(by_model.get((p['dim'],k),()))
        def distance(j):return math.dist(p['position'],rows[j]['position'])
        options=[j for j in candidates if p['hours']==rows[j]['hours'] and
                 (p['model']==rows[j]['related'] or p['related']==rows[j]['model']) and
                 p['model']!=rows[j]['model'] and distance(j)<=max(80,p['distance'])]
        # Co-located neon details and their PS2 LODs can switch at different
        # hours. Keep both CTimeModelInfo windows. SA resolves visibility per
        # entity and suppresses the parent when the detail is actually drawn.
        if not options and p['hours']:
            options=[j for j in candidates if rows[j]['hours'] and rows[j]['related']==p['model']
                     and p['model']!=rows[j]['model'] and rows[j]['position']==p['position']]
        if options:
            parent=min(options,key=lambda j:(distance(j),j))
            p['parent']=parent
            groups[parent].append(i)
    # SA's IPL parser has a 4096-entry temporary array. A detail and its LOD
    # must share the same file because the parent number is a local line index.
    batches=[[]]
    for root,p in enumerate(rows):
        if p['parent']!=-1:continue
        block=[root,*groups[root]]
        check(len(block)<256,'too many SA LOD children')
        if len(batches[-1])+len(block)>3500:batches.append([])
        batches[-1].extend(block)
    return batches

def physical(rows):
    ide={}
    for path in (SOURCE/'data').rglob('*.ide'):
        for i,name in re.findall(r'(?im)^\s*(\d+)\s*,\s*(\w+)',path.read_text('latin1')):
            ide[int(i)]=name.lower()
    donors={}
    for line in (SOURCE/'data/object.dat').read_text('latin1').splitlines():
        fields=re.split(r'[,\s]+',line.partition(';')[0].strip())
        if len(fields)>=13 and fields[0][0].isalnum():donors[fields[0].lower()]=fields[1:]
    groups={};counts=Counter()
    for p in rows:
        oid=p['objectData'];root=p['root']
        # Inert 99999-mass foliage takes no impulses. Stream it as static scenery
        # to keep the 2500 native dummies available for doors and dynamic props.
        if oid==0 and not root:kind='static_object'
        elif oid<0 and not root:kind='building'
        else:
            base=donors.get(ide.get(root,''),[])
            args=list(base) if base else ['99999','99999','.99','.1','50','0','1','0','0','1','0','0']
            if p['properties']:
                mass,turn,drag,bounce,buoy,uproot,mult,damage,response,camera,boom,_=p['properties']
                args[:7]=[f'{v:.6g}'for v in (mass,turn,drag,bounce,.8*mass/buoy if buoy else 50,uproot,mult)]
                if not base:args[7:11]=[str(20 if damage else 0),str(response if response<=5 else 0),str(int(bool(camera))),str(int(bool(boom)))]
            if 'hitPoints' in p:
                args[7]='20';args[8]='0';args[6]=f"{100/max(1,p['hitPoints']):.6g}"
            if int(args[7])==200 and not p['fragments']:args[7]='20'
            kind='breakable_object' if int(args[7]) or int(args[10]) else 'object'
            groups[p['name']]=' '.join(args)
        p['kind']=kind
        counts[kind]+=1
    check(counts['object']+counts['breakable_object']<2450,'SA dummy pool')
    check(len(set(groups.values()))<150,'SA object profile pool')
    (OUT/'object.dat').write_text(''.join(f'{k} {v}\n' for k,v in groups.items())+'*\n',encoding='ascii')
    return counts

def compile_world():
    world=json.loads((OUT/'world.json').read_text())
    rows=world['placements']
    from tools.Assets.ide import definitions
    (OUT/'city.ide').write_text(definitions(world['models'].values()),encoding='ascii')
    counts=physical(rows)
    batches=assign_lods(rows)
    scopes={p['dim'] for p in rows}
    office=next(d for h,s,d,m,*rest in world['swaps'] if m==6466)
    areas={0:0,office:2}
    # CEntity stores a signed byte. SA reserves area 13 for always-visible entities.
    occupied=defaultdict(list)
    locations=defaultdict(list)
    for p in rows:locations[p['dim']].append(p['position'])
    for d in sorted(scopes-set(areas),key=lambda x:-len(locations[x])):
        # Only reuse an area when the two PS2 room footprints are well outside
        # each other's streaming radius. Keep the most populated rooms unique.
        for n in sorted((i for i in range(3,128) if i!=13),key=lambda i:len(occupied[i])):
            if all(math.dist(a,b)>1200 for a in locations[d] for b in occupied[n]):
                areas[d]=n;occupied[n].extend(locations[d]);break
        check(d in areas,'SA room capacity')
    exteriors={p['entity']:p for p in rows if p['dim']==0 and p['tier']=='high'}
    with (OUT/'shells.tsv').open('w') as f:
        for p in rows:
            if p['dim'] and p['entity'] in exteriors and p['tier']=='high':
                out=exteriors[p['entity']]
                print(areas[p['dim']],out['slot'],*out['position'],file=f)
    files=[]
    for idx,part in enumerate(batches):
        name=f"city{idx or ''}.ipl"
        nxt={i:j for j,i in enumerate(part)}
        lines=['inst']
        for j in part:
            p=rows[j]
            lod=nxt[p['parent']] if p['parent']!=-1 else -1
            p.update(area=areas[p['dim']],ipl=idx,index=nxt[j],lod=lod)
            lines.append(f"{p['slot']}, {p['name']}, {p['area']}, "+', '.join(f'{n:.8f}' for n in (*p['position'],*p['rotation']))+f', {lod}')
        (OUT/name).write_text('\n'.join([*lines,'end','']),encoding='ascii')
        files.append(name)
    with (OUT/'rooms.tsv').open('w') as f:
        for h,state,dim,mid,x,y,z,r in world['swaps']:
            print(h,state,areas[dim],x,y,z,r,file=f)
    # Use the local VCS project's PS2 portal registry only for paired landing
    # coordinates. Do not mount any external map or infer unverified destinations.
    coverage=json.loads((ROUTES.parent/'portal-coverage.json').read_text())
    logical=areas.copy()
    for shop in coverage['shops']+coverage['kingKnuts']:
        check(any(r['model']==shop['model'] and r['dim']==shop['sourceDimension'] for r in rows),'invalid room alias')
        logical[shop['dimension']]=areas[shop['sourceDimension']]
    # Some entries deliberately share a single interior model. Match the
    # inbound endpoint to its actual PS2 template, retaining the return door.
    shared={s['id']:s['portals'][1] for s in coverage['kingKnuts'] if s.get('reusesDowntownInterior')}
    ignored=[];routes=[]
    for pair in ET.parse(ROUTES).getroot():
        if len(pair)!=2 or any(int(node.get('dimension','0')) not in logical for node in pair):
            ignored.append(pair.get('id'));continue
        if pair.get('id') in shared:
            pair[1].attrib.update(shared[pair.get('id')])
        for a,b in (pair,list(reversed(pair))):
            def area(p):return logical[int(p.get('dimension','0'))]
            routes.append([pair.get('id'),area(a),*[float(a.get(k)) for k in ('x','y','z','width','depth','yaw')],
                           area(b),*[float(b.get(k))for k in ('spawnX','spawnY','floorZ','heading')]])
    (OUT/'enex.tsv').write_text(''.join(' '.join(map(str,line))+'\n' for line in routes))
    (OUT/'placements.json').write_text(json.dumps(rows,separators=(',',':')))
    info=dict(ipl=files,placements=len(rows),classes=counts,links=sum(r['lod']!=-1 for r in rows),
              tiers=Counter(r['tier']for r in rows),areas=areas,swaps=len(world['swaps']),portals=len(routes)//2,excluded=ignored)
    (OUT/'index.json').write_text(json.dumps(info,indent=2))
    print({k:v for k,v in info.items() if k!='areas'})
if __name__=='__main__':compile_world()
