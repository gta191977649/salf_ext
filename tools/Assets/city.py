"""Convert the PS2 island, interior and streamed entity data to the private VCS pack."""
from pathlib import Path
import sys,json,re,struct,collections,math,hashlib
from tools.Assets.disc import ISO,Disc,ROOT,check,sha
from tools.Assets.player_assets import DiscFile,DIGESTS
from tools.Assets.player_world import ipl_quaternion
from tools.Assets.ide import ModelDefinitions, name_inputs
from tools.Build.sandbox import SOURCE
sys.path[:0]=['D:/dev/MTA-VCS/tools','D:/dev/mta_map_tools']
import convert as cv, renderware
from ps2 import GameData,Level,Water
from modelnames import NameRegistry

OUT=ROOT/'build/city'
BASE=ROOT/'build/player'
class WorldNames(NameRegistry):
    """Keep established SA slots while separating geometry shared by different PS2 models."""
    def __init__(self):
        super().__init__(19)
        self.owners = {}
        self.variants = set()

    def claim(self, key, preferred):
        if self.owners.setdefault(key, preferred) == preferred:
            return super().claim(key, preferred)
        # A shared mesh does not imply a shared CTimeModelInfo, COL or draw distance.
        name = super().claim(key + ":" + preferred, "vca" + preferred[3:])
        self.variants.add(name)
        return name


def build():
    OUT.mkdir(exist_ok=True)
    inputs={**DIGESTS,'MALL.LVZ':'05f99c88f0442700808505940e79d32263e882c30bb88c08a5831f22d855be57',
            'MALL.IMG':'023d5744e5590d73b625f5042371938e37cbeb89b9b36698f09d4e2e57ad872e',
            'BEACH.LVZ':'2c4070abd5332fe980562bafdd79644acc37e3feda1b9e77f3ee98adfa3c12f5',
            'BEACH.IMG':'0a56d39a64a053d196a46967969fcbfff9408b4ed8b9b5e46c9645f571cbd3c5'}
    cache=OUT/'city.json'
    coverage=Path('D:/dev/MTA-VCS/mods/deathmatch/resources/[vcs]/vcs/portal-coverage.json')
    deps=[Path(__file__),Path(__file__).with_name('ide.py'),coverage,BASE/'baxter.json',cv.LINKS,
          Path(cv.__file__),Path(renderware.__file__),*name_inputs(cv.ROOT)]
    signature=sha(''.join(sha(f.read_bytes()) for f in deps).encode())
    iso=Disc(ISO)
    files={}
    for name,digest in inputs.items():
        blob=iso.file(name)
        check(sha(blob)==digest,name)
        files[name]=blob
    if cache.exists():
        last=json.loads(cache.read_text())
        if last['signature']==signature and all(sha((OUT/k).read_bytes())==v for k,v in last['files'].items()):
            print('Verified map cache',last['counts']);return
    disc=DiscFile(files)
    game=GameData(disc)
    metadata=ModelDefinitions(game,cv)
    entities={i:(model,matrix,area) for i,model,matrix,area in game.entities()}
    links=cv.linked_models(game)
    with (disc/'GTA3PS2.IMG').open('rb') as f:collisions=cv.load_collisions(game,f)
    base=json.loads((BASE/'baxter.json').read_text())
    existing={(p['entity'],next(m['sourceId'] for m in base['models'] if m['id']==p['id'])) for p in base['placements']}
    from ps2 import Instance,MALL_SCOPE
    from object_physics import breakable_placement
    from tools.Assets.disc import u32
    # Remaining SA slots are allocated after the original campaign IDs and Baxter stage.
    used=set(range(19000,19085))
    for ide in (SOURCE/'data').rglob('*.ide'):
        used.update(map(int,re.findall(r'(?m)^\s*(\d+)[,\s]',ide.read_text('latin1'))))
    used.update(range(4763,4804))
    used.update(range(3136,3164))
    ids=collections.deque(n for n in range(19999,1099,-1) if n not in used)
    groups={};catalog={};overviews=set();swaps={}
    for idx,name in enumerate(('BEACH','MAINLA','MALL'),1):
        level=Level(disc,name);groups[name]=level
        for key,parts in cv.level_items(level,idx,links,entities).items():
            scope,entity,model,mode=key
            if mode=='superlod' and model in cv.ISLAND_OVERVIEW_MODELS:
                overviews.add(entity);continue
            score=(len(parts),sum(p[0].render_pass!=2 for p in parts.values()))
            if key not in catalog or score>catalog[key][0] or (model==2664 and name=='MAINLA'):
                catalog[key]=(score,name,parts)
            if scope[1] and name!='MALL':
                for e,h,state,src,replacement,slot,_ in level.swaps:
                    if (entity,model)!=(e,replacement) or cv.interior_dimension(name,slot,state)!=scope[1]:continue
                    ptr=u32(game.data,game.model(model)+20)
                    if not ptr:continue
                    m=entities[e][1]
                    dx,dy,dz,r=struct.unpack_from('<4f',game.data,ptr)
                    center=[m[12+j]+dx*m[j]+dy*m[4+j]+dz*m[8+j] for j in range(3)]
                    swaps[h,state]=[h,state,scope[1],model,*center,r]
    report={'effects':collections.Counter(),'surfaces':collections.Counter(),'empty_render_models':[],'missing_prop_textures':{}}
    names=WorldNames()
    models,assets,locations,shapes={},{},{},{}
    rows=[];txds=collections.defaultdict(list);counts=collections.Counter()
    pointers={game.model(i):i for i in range(game.model_count) if game.model(i)}
    def add(key,parts,lib,land):
        scope,e,m,mode=key
        ptr=game.model(m)
        related=pointers.get(u32(game.data,ptr+60)) if game.data[ptr+16] in (1,3) else None
        oid=struct.unpack_from('<h',game.data,ptr+26)[0] if mode=='high' else -1
        phys,fragments=breakable_placement(game,m) if mode=='high' else ({},False)
        props=list(struct.unpack_from('<7f5B',game.data,u32(game.data,116)+oid*36)) if oid>=0 else []
        if (e,m) in existing and mode=='high':
            p=next(p for p in base['placements'] if p['entity']==e and any(b['sourceId']==m and b['id']==p['id'] for b in base['models']))
            pos=p['position'];q=p['rotationIPL'];name=p['name'];i=p['id']
            distance=cv.draw_metadata(game,m,mode,None)[1]
            hours=next(b['hours'] for b in base['models'] if b['id']==i)
        else:
            result=cv.make_model(game,key,parts,lib,collisions,report,names,'vcw'+str(m))
            if not result:return
            attrs,_,place,geometry,coll,bounds,_,textures,name,effects=result
            pos=[float(place['pos'+a]) for a in 'XYZ']
            q=ipl_quaternion(float(place['rot'+a]) for a in 'XYZ')
            shape=cv.fit_light_bounds(cv.fit_collision_bounds(coll,bounds),effects)
            shape=shape[:8]+name.encode().ljust(22,b'\0')+shape[30:]
            distance=float(attrs['lodDistance'])
            meta=metadata.read(m,attrs,mode)
            hours,mode=meta['hours'],meta['mode']
            if name not in models:
                slot=ids.pop() if name in names.variants else ids.popleft()
                draw=min(299,distance) if mode=='high' else distance
                info=dict(id=slot,name=name,txd='generic',distance=distance,drawDistance=draw,**meta)
                models[name]=info;assets[name+'.dff']=geometry
                shapes[name]=shape;locations[name]=pos
                if textures:txds['vcs'+land.lower()].append((info,{t:lib.hashes[t] for t in textures}))
            else:
                info=models[name]
                check(assets[name+'.dff']==geometry and info['sourceId']==m and info['hours']==hours and
                      info['mode']==mode and info['distance']==distance,'incompatible geometry '+name)
                info['flags'] |= meta['flags']
                info['drawLastPass'] |= meta['drawLastPass']
            i=models[name]['id']
        rows.append(dict(entity=e,model=m,slot=i,name=name,dim=scope[1],tier=mode,related=related,
                         distance=distance,position=pos,rotation=q,objectData=oid,properties=props,
                         root=int(phys.get('physicsRoot',0)),fragments=fragments,hours=hours))
        counts[land]+=1
        if len(rows)%1000==0:print('Converted',len(rows),'placements',len(models),'models',flush=True)
    for land,lvl in groups.items():
        lib=cv.LevelAssets(lvl,lvl.img.read_bytes(),lvl.resources())
        for key,(_,owner,parts) in sorted(catalog.items()):
            if owner==land:add(key,parts,lib,land)
    represented={k[1] for k in catalog}|overviews
    with (disc/'GTA3PS2.IMG').open('rb') as f:
        libs={}
        for e,(m,transform,_) in entities.items():
            if e in represented:continue
            if m not in libs:
                libs[m]=cv.StreamAssets(game,f,m,report) if game.stream_asset(f,m)[:4]==b'ldm\0' else None
            if libs[m] is None:continue
            x,y,z=transform[12:15]
            room=MALL_SCOPE if 300<x<600 and 900<y<1400 and -205<z<-150 else (0,0)
            selection=Instance(0,4,e,0,(),transform,False),transform,(m,transform,0),None
            add((room,e,m,'high'),{0:selection},libs[m],'props')
        # Match existing PS2 marker registrations to this exact disc's swap table.
        # Furniture transforms are shared by stores using the same room template.
        rooms={}
        shared=u32(game.data,u32(game.data,u32(game.data,96))+56)
        furniture={}
        for shop in json.loads(coverage.read_text())['shops']:
            dim=shop['sourceDimension']
            check(swaps[shop['hash'],shop['state']][2]==dim and any(p['model']==shop['model'] and p['dim']==dim for p in rows),'wrong shop template')
            if dim in rooms:
                check(rooms[dim]==shop['furniture'],'inconsistent shop markers')
                continue
            rooms[dim]=shop['furniture']
            for n,item in enumerate(rooms[dim],1):
                x,y,z,heading=item['transform'];m=item['model']
                angle=math.radians(heading);c=math.cos(angle);s=math.sin(angle)
                transform=(c,s,0,0,-s,c,0,0,0,0,1,0,x,y,z,1)
                e=-100*dim-n
                if m not in furniture:
                    furniture[m]=cv.StreamAssets(game,f,m,report,shared_dictionary=shared)
                selection=Instance(0,4,e,0,(),transform,False),transform,(m,transform,0),None
                add(((1,dim),e,m,'high'),{0:selection},furniture[m],'shops')
                check(rows[-1]['entity']==e,'missing shop prop')
                rows[-1].update(hitPoints=item['health'],root=1297)
    assets.update(cv.pack_texture_dictionaries(txds))
    chunks=collections.defaultdict(bytearray)
    for name,col in shapes.items():
        x,y,z=locations[name]
        chunks[math.floor(x/800),math.floor(y/800)]+=col
    for i,blob in enumerate(chunks.values()):assets[f'vcgeo{i:02}.col']=blob
    world=dict(models=models,placements=rows,swaps=list(swaps.values()),missingTextures=report['missing_prop_textures'])
    (OUT/'world.json').write_text(json.dumps(world,separators=(',',':')))
    renderware.img(OUT/'city.img',sorted(assets.items()))
    water=[r for r in Water.from_game(game.data).eagle() if not r.startswith('#')]
    (OUT/'water.dat').write_text('processed\n'+''.join(water),encoding='ascii')
    counts.update(models=len(models),placements=len(rows),entries=len(assets),cols=len(chunks),water=len(water),empty=len(report['empty_render_models']))
    print('Ready',counts)
    cache.write_text(json.dumps(dict(signature=signature,counts=counts,files={k:sha((OUT/k).read_bytes()) for k in ('world.json','city.img','water.dat')}),indent=2))
if __name__=='__main__':build()
