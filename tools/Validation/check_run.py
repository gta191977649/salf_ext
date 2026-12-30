"""Require an ordered record from a single game run. Does not simulate input."""
import argparse, json, re
from pathlib import Path
from tools.Assets.disc import ROOT,EXPECTED

def victor_model():
    """Resolve the original player slot through the installed VCS binding table."""
    host = ROOT / 'build/sandbox'
    package = host / 'update/gtavcs'
    manifest = package / 'data/gta.dat'
    if not manifest.is_file():
        return 9
    for line in manifest.read_text('ascii').splitlines():
        fields = line.split()
        if fields[:2] != ['#STORIES', 'LEGACY_SLOTS']:
            continue
        table = (host / fields[2]).resolve()
        if not table.is_relative_to(package.resolve()):
            raise ValueError('player bindings outside the active VCS package')
        for row in table.read_text('ascii').splitlines():
            source, slot, kind = row.split()
            if source == '9' and kind == 'ped':
                return int(slot)
        raise ValueError('missing VCS player binding')
    return 9


def inspect(path,require_input=False):
    log=path.read_text(encoding='utf8',errors='replace')
    if 'HALT ' in log or 'BLOCKED ' in log:raise ValueError('game bridge halted')
    if 'PREVIEW ' in log:raise ValueError('preview mode cannot certify the full opening')
    idx=0
    def expect(pattern):
        nonlocal idx
        found=re.search(pattern,log[idx:],re.M)
        if not found:raise ValueError('not recorded yet: '+pattern)
        idx+=found.end()
        return found
    if log.startswith('BUILD '):
        expect(r'\ABUILD asi=[0-9a-f]{64} scm=' + EXPECTED + r'\n')
    pack=log.startswith('PACK MPACK4 VCS4 ', idx)
    if pack:
        expect(r'^PACK MPACK4 VCS4 main=248547 archive=PS2\.MAIN\.SCM')
        expect('^resident_sha256=be83da4b72ed19b651098cb4ee562f437c1d089468af33263d9ce3e015e76bc2')
        for index in range(5):expect('^SEGMENT id='+str(index)+' ')
        if re.search(r'^TICK .* wanted=[1-9]',log,re.M):
            raise ValueError('unexpected wanted level')
    else:
        expect('^scm_sha256='+EXPECTED)
    expect('INITPLA m=4 ip=0x3fb03 op=0028')
    player = int(expect(r'^HOST Victor model=(\d+) actor=[1-9]')[1])
    if player != 9 and player != victor_model():
        raise ValueError(f'unexpected Victor model {player}')
    if pack:
        for index in (5,6):expect('^SEGMENT id='+str(index)+' ')
    expect('MAIN m=-1 ip=0x7a96 op=0289 7')
    if pack:
        expect('^SEGMENT id=7 offset=261174 size=23532 sha256=2e0fe115868c1e772a98a6e0fd493711974c5d5b8626da1525908fabdabd2fdf')
    expect('^MISSION_TEXT JER_A1')
    # Older traces used the segment label until thread names were decoded.
    mission = r'(?:mission7|CH_JERR m=7)'
    expect(r'^CONTROL 0 ' + mission + r'(?= |$)')
    for _ in range(11):expect('^SHOT at ')
    expect('op=01cb .*"JERA1"')
    expect('^OFFICE loaded camera=8413 actors=7 voice_ms=140224')
    expect('^OFFICE started')
    expect('^OFFICE frame=.* anims=3 ')
    expect('^OFFICE frame=8412 .*subtitles=34')
    applied=0
    if pack:
        pair=expect(r'^FACE sample=8412 victor=(\d+) jerry=(\d+) vertices=612')
        applied=int(pair[1])
        if applied!=int(pair[2]) or applied<1000:raise ValueError('incomplete facial updates')
    expect('^OFFICE cleared')
    for _ in range(2):expect('^SHOT at ')
    for cue in 'ABCD':expect('^AUDIO playing JERA1A'+cue)
    expect(r'^CONTROL 1 ' + mission + ' ')
    handoff=idx
    pos=expect(r'^TICK .*padlock=0 pos=(-?[\d.]+),(-?[\d.]+),(-?[\d.]+)')
    result=tuple(map(float,pos.groups()))
    if not (-1650<result[0]<-1580 and -170<result[1]<-90 and 10<result[2]-(0 if pack else 400)<25):
        raise ValueError('player not in exterior area '+str(result))
    movements=re.findall(r'^MOVE x=(-?\d+) y=(-?\d+) lock=0 player=(.+)',log,re.M)
    if pack and not re.search(r'^TICK .*padlock=0 pos=.* wanted=0$',log[handoff:],re.M):
        raise ValueError('no post-intro wanted-level check')
    delta=0.
    key=re.search(r'^MOVE x=(-?\d+) y=(-?\d+) lock=0 player=(-?[\d.]+),(-?[\d.]+),',log[handoff:],re.M)
    if key and any(map(int,key.groups()[:2])):
        x,y=map(float,key.groups()[2:])
        for u,v in re.findall(r'^(?:TICK .*padlock=0 pos=|MOVE .*lock=0 player=)(-?[\d.]+),(-?[\d.]+),',log[handoff+key.end():],re.M):
            delta=max(delta,((float(u)-x)**2+(float(v)-y)**2)**.5)
    if require_input:
        if delta<.5:raise ValueError('less than 0.5 m of movement after directional input')
        heights=re.findall(r'^TICK .*padlock=0 pos=[\d.,-]+,(-?[\d.]+)',log[handoff:],re.M)
        if len(heights)<2:raise ValueError('wait for the second post-control sample')
        if any(not (14.2<float(h)<15.6) for h in heights[:2]):raise ValueError('player left the pavement')
        if pack:
            ground=re.findall(r'^GROUND handoff player=[-\d.]+,[-\d.]+,([-\d.]+) z=([-\d.]+) model=(\d+)',log[handoff:],re.M)
            if len(ground)<25 or not all(.65<float(z)-float(floor)<1.6 and int(mid)>0 for z,floor,mid in ground[:25]):
                raise ValueError('player is not standing on collision during the handoff')
    return dict(loader='MPACK4' if pack else 'legacy overlay',displacement=round(delta,3),mission='JER_A1',playerPosition=result,padLock=0,shotCount=log.count('SHOT at '),
                movementEvents=len(movements),
                faceUpdatesPerActor=applied,finalSample=8412,missingOpcodes=log.count('\nUNBOUND '),
                note='Sequence check only. Verify visuals, HUD and input separately.')
if __name__=='__main__':
    p=argparse.ArgumentParser()
    p.add_argument('log',type=Path,nargs='?',default=ROOT/'build/runtime.log')
    p.add_argument('--require-input',action='store_true')
    args=p.parse_args()
    try:print(json.dumps(inspect(args.log,args.require_input),indent=2))
    except ValueError as e:raise SystemExit(str(e))
