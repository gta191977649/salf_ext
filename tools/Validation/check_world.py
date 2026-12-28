"""Audit SA engine gate outcomes against both directions of the mounted registry."""
import argparse, json, re, shutil
from PIL import Image
import numpy as np
from tools.Assets.disc import ROOT, check

BUILD=ROOT/'build'
DLC=BUILD/'sandbox/update/gtavcs/data/maps'
OUT=BUILD/'world-test'

def yellow_marker(frame):
    # The test camera aims at the trigger, away from the radar and HUD.
    # Include dimmed samples during the fade at the first controllable frame.
    with Image.open(frame) as im:
        h,w=im.height,im.width
        patch=np.asarray(im)[h//5:h*2//3,w*2//5:w*3//5,:3].astype(np.int16)
    r,g,b=patch.transpose(2,0,1)
    hit=(r>38)&(g>38)&(np.minimum(r,g)>2*b+25)&(abs(r-g)<22)
    return int(hit.sum())

def verify(src,frames,registry,dest):
    log=(src/'runtime.log').read_text(encoding='utf-8',errors='replace')
    routes=[row.split() for row in (registry/'enex.tsv').read_text().splitlines()]
    index=json.loads((registry/'index.json').read_text())
    check(len(routes)==2*index['portals'] and len(routes)>0,'bad registry')
    m=re.search(r'^WORLD_TEST end passed=(\d+) total=(\d+) entities=(\d+) lods=(\d+) superlods=(\d+)$',log,re.M)
    check(m and not re.search(r'^(HALT|BLOCKED|FAULT)\b',log,re.M),'incomplete sweep or runtime fault')
    passes,total,entities,lods,superlods=map(int,m.groups())
    lines=re.findall(r'^DOOR (\d+) (\S+) (\d+)->(\d+) ok=(\d) error=(\S+) floor=(\S+) rawZ=(\S+) scmZ=(\S+)$',log,re.M)
    check(len(lines)==total==len(routes),'incomplete door observations')
    markers=re.findall(r'^MARKER (\d+) (\S+) area=(\d+) submitted=(\d)$',log,re.M)
    check(len(markers)==total,'incomplete marker observations')
    results=[]
    for n,(line,route) in enumerate(zip(lines,routes)):
        num,name,a,b,ok,error,z,raw,scm=line
        check(abs(float(raw)-float(scm))<.001,'0043 coordinate mismatch')
        check(int(num)==n and [name,a,b]==[route[0],route[1],route[8]],'door order mismatch')
        if ok=="1":check(abs(float(raw)-float(route[11])-1)<1.8,"native Z mismatch")
        check(markers[n][:3]==(num,name,a),'wrong marker route')
        views=[f'{530000+n}.bmp',f'{540000+n}.bmp']
        pixels,screenshot=max((yellow_marker(frames/view),view) for view in views)
        results.append(dict(frame=screenshot,submitted=markers[n][3]=='1',yellow_pixels=pixels,id=n,door=name,source=int(a),destination=int(b),passed=bool(int(ok)),
                            error=list(map(float,error.split(','))),floor=float(z),sa_z=float(raw),scm_z=float(scm),target_z=float(route[11])))
    failures=[r['id'] for r in results if not r['passed']]
    check(passes+len(failures)==total and entities>0,'inconsistent sweep')
    car=re.search(r'^DEPTH_CAR op=004D native=(\S+) scm=(\S+) ok=1$',log,re.M)
    check(car and float(car[1])< -100 and abs(float(car[1])-float(car[2]))<.001,'missing vehicle depth test')
    missed=[r['id'] for r in results if not r['submitted'] or r['yellow_pixels']<500]
    report=dict(markers_visible=total-len(missed),markers_to_review=missed,vehicle={'opcode':'004D','sa_z':float(car[1]),'scm_z':float(car[2])},passed=passes,total=total,failed=failures,mode='scripted trigger and landing check, paused mission',
                peak_visible=dict(entities=entities,lods=lods,superlods=superlods),results=results)
    dest.mkdir(parents=True,exist_ok=True)
    if src!=dest:
        for path in [src/'runtime.log',registry/'enex.tsv',registry/'index.json',*frames.glob('52*.bmp'),*frames.glob('53*.bmp'),*frames.glob('54*.bmp')]:
            shutil.copy2(path,dest/path.name)
    (dest/'report.json').write_text(json.dumps(report,indent=2)+'\n')
    print(f'ENEX {passes}/{total} directions, render peaks {entities}/{lods}/{superlods}')
    print(f'Yellow markers {total-len(missed)}/{total}, review: {missed}')
    check(not missed,'missing entrance marker')
    check(not failures,f'failed directions {failures}')

if __name__=='__main__':
    p=argparse.ArgumentParser()
    p.add_argument('--archived',action='store_true')
    if p.parse_args().archived:verify(OUT,OUT,OUT,OUT)
    else:verify(BUILD,BUILD/'sandbox/probe',DLC,OUT)
