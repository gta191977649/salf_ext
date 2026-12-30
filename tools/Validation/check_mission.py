"""Verify one scripted engine run against the unmodified US PS2 MAIN.SCM."""
import argparse, csv, json, re, shutil, struct
from collections import Counter, defaultdict
from pathlib import Path
from tools.Assets.disc import EXPECTED, ROOT, inspect_scm, sha, check

BUILD=ROOT/'build'
DLC=BUILD/'sandbox/update/gtavcs'
OUT=BUILD/'mission-test'

def check_objectives(log):
    """Compare SA's actual active C3dMarkers with the VCS instruction inputs."""
    samples = defaultdict(list)
    for phase, block in re.findall(r'^OBJECTIVE phase=(\d+) .*\n((?:NATIVE_.*\n)*)', log, re.M):
        markers = []
        for row in block.splitlines():
            if not row.startswith('NATIVE_MARKER '):
                continue
            fields = dict(word.split('=', 1) for word in row.split()[1:])
            if fields['active'] == '1':
                markers.append(fields)
        samples[int(phase)].append(markers)

    def xy(args):
        raw = [int(w.split('=')[1]) for w in args.split()[:2]]
        return struct.unpack('<ff', struct.pack('<ii', *raw))

    def cylinders(phase, sample=0):
        return [m for m in samples[phase][sample] if m['type'] == '1']

    def red_at(marker, point, expected):
        x, y = map(float, marker['pos'].split(',')[:2])
        return (abs(x - point[0]) < .02 and abs(y - point[1]) < .02 and
                float(marker['size']) == expected and marker['rgba'].startswith('255,0,0,') and
                int(marker['rgba'].split(',')[-1]) > 0)

    check(all(len(samples[p]) == 1 for p in (15, 20, 30, 60, 70, 80, 88)) and
          len(samples[999]) == 2, 'incomplete native objective trace')
    arrows = [tuple(map(int, m['rgba'].split(','))) for m in samples[15][0] if m['type'] == '5']
    check(not cylinders(15) and any(b > max(r, g) and a for r, g, b, a in arrows),
          'bike arrow must match the blue objective')
    check(not cylinders(30), 'airport marker survived arrival')
    # SET_SCRIPT_NAME can change the displayed thread name during a mission.
    points = re.findall(r'^BLIP \d+ \S+ m=7 ip=0x[0-9a-f]+ op=00c3 (.+)$', log, re.M)
    check(len(points) == 5, 'unexpected mission coordinate blips')
    radii = {20: 5, 60: 2, 70: 2, 80: 10, 88: 2}
    for (phase, radius), args in zip(radii.items(), points):
        active = cylinders(phase)
        check(len(active) == 1 and red_at(active[0], xy(args), radius), f'wrong cylinder at phase {phase}')
    if 'HUD_FRAME ' in log:
        # The first locate can follow its blip by a script tick. Once the
        # authored radius appears, no redraw may revert to the default size.
        frames = re.findall(r'^HUD_FRAME ms=\d+ phase=80(.*?) brief=', log, re.M)
        expected = f" marker={cylinders(80)[0]['id']},1,10,255,0,0"
        live = [i for i, markers in enumerate(frames) if expected in markers]
        check(len(live) >= 2 and live[-1] - live[0] + 1 == len(live),
              'interrupted or resized barracks objective between script ticks')
    check(any(m['type'] == '6' for m in samples[88][0]), 'lost entrance arrow')
    arrival = re.search(r'^PHASE 70 .*\n(?:.*\n)*?TEST travel ([^,]+),([^,]+),', log, re.M)
    check(arrival and all(abs(float(v) - p) < .02 for v, p in zip(arrival.groups(), xy(points[2]))),
          'Fort Baxter test bypassed the objective')
    door = re.search(r'^\d+ SAFEHOU .* op=0479 (.+)$', log, re.M)
    start = re.search(r'^\d+ STR_JER .* op=0248 (.+)$', log, re.M)
    check(door and any(red_at(m, xy(door[1]), 1) for m in cylinders(999)), 'missing scripted interior exit')
    outside = cylinders(999, 1)
    check(start and len(outside) == 1 and red_at(outside[0], xy(start[1]), 3),
          'stale objective or missing next mission start')
    return radii

def missing(source, info, dest):
    names={int(l[:4],16):l[5:] for l in (DLC/'data/opcodes.txt').read_text().splitlines()}
    calls=defaultdict(list)
    for row in source.read_text().splitlines():
        _,stage,status,desc=row.split('\t',3)
        m=re.search(r'm=7 ip=0x([0-9a-f]+) op=([0-9a-f]+)',desc,re.I)
        check(m and status=='2','invalid or faulting audit entry: '+row)
        pc,op=int(m[1],16),int(m[2],16)&0x7fff
        scope='segment' if info['ip']<=pc<info['ip']+info['size'] else 'shared'
        calls[scope,op].append((pc,int(stage)))
    with dest.open('w',encoding='utf-8',newline='') as f:
        t=csv.writer(f,delimiter='\t')
        t.writerow(['scope','opcode','name','sites','first_phase','first_pc'])
        for (scope,op),sites in sorted(calls.items()):
            t.writerow([scope,f'{op:04X}',names.get(op,'?'),len(sites),sites[0][1],hex(sites[0][0])])
    return dict(segment_opcodes=sum(scope=='segment' for scope,op in calls),
                thread_opcodes=len({op for scope,op in calls}),thread_sites=sum(map(len,calls.values())))

def check_execution(log, statuses):
    check(not re.search(r'^ASSIST (?:kill enemy|debug) ', log, re.M), 'console-assisted gameplay')
    modes = re.findall(r'^resident_sha256=\w+ mode=(\w+)', log, re.M)
    check(len(modes) == 1 and modes[0] in ('strict', 'exploration'), 'expected a single mission test session')
    check(not re.search(r'^(ASSERT|FROZEN|SUSPENDED|FAILED|HALT|BLOCKED|FAULT|UNKNOWN|MESSAGE M_FAIL)\b', log, re.M),
          'VM error, suspended worker or mission failure')
    if modes[0] == 'strict':
        check(set(statuses) == {'HOST', 'VM'} and not re.search(r'^(?:UNBOUND |(?:WARNING|INFO) MISSING )', log, re.M),
              'strict run contains unsupported commands or incomplete status data')
    else:
        # Keep archived exploration traces readable without certifying progression.
        check({'HOST', 'VM'} <= set(statuses) <= {'HOST', 'VM', 'MISSING'}, 'unexpected opcode status')
    return modes[0]

def verify(src,frames,meta,dest):
    log=(src/'runtime.log').read_text(encoding='utf-8',errors='replace')
    statuses=Counter(r['status'] for r in csv.DictReader((src/'opcodes.tsv').read_text().splitlines(),delimiter='\t'))
    mode=check_execution(log,statuses)
    scm=(DLC/'data/main.scm').read_bytes()
    disc=inspect_scm(scm)
    check(disc['sha256']==EXPECTED,'different PS2 MAIN.SCM')
    mission=disc['missions'][7]
    check(f"resident_sha256={sha(scm[:8+disc['main_size']])}" in log,'resident hash')
    for s in disc['missions'][:8]:
        check('SEGMENT id={index} offset={file_offset} size={size} sha256={sha256}'.format(**s) in log,'segment mismatch')
    world=json.loads(meta.read_text())
    pools=[tuple(map(int,x)) for x in re.findall(r'pool=(\d+)/(\d+)',log)]
    check(f"WORLD swaps={world['swaps']} enex={world['portals']}" in log and len(pools)==3,'world metadata')
    check(all(0<=used<cap for used,cap in pools),'world pool full')
    check(pools[0][0]==world['classes']['building']+world['classes']['static_object']
          and pools[2][0]==world['classes']['object']+world['classes']['breakable_object'],'IPL counts')
    phases=[int(x) for x in re.findall(r'^PHASE (\d+) ',log,re.M)]
    check(phases==[0,10,15,20,30,50,60,70,80,84,88,90,997,999],f'phase trace {phases}')
    cursor=0
    for text in ['SKIP pad44','SKIP office','PHASE 15 ','TEST airport','PHASE 30 ','OBJECT model=-32 ',
                 'PHASE 60 ','TEST swim toward objective','PHASE 88 ','SHELL disabled=1 area=',
                 'PHASE 90 ','PHASE 997 ','MESSAGE M_PASS MISSION PASSED!','SCORE before=0 delta=50 after=50',
                 'REGISTER JER_A01 host=JER_A01','PROGRESS 1','MISSION cleanup 7','PHASE 999 ',
                 'GROUND after-pass ','TEST exit through ARMYH','CONTROL 0 SAFEHOU ','AREA 0 xyz=',
                 'op=047a ','CONTROL 1 SAFEHOU ','GROUND after-exit ']:
        cursor=log.find(text,cursor)
        check(cursor>=0,'missing or out of order: '+text)
    check(re.search(r'^PHASE 999 ms=\d+ control=1$',log,re.M),'lost player control')
    objectives = check_objectives(log)
    if 'HELP_TEST ' in log:
        exit_log = log.partition('GROUND after-exit ')[2]
        hint = re.search(r'^(\d+) GAMHELP .* op=037b .* "H_HUD04" (\d+)$', exit_log, re.M)
        check(hint, 'missing post-barracks hint')
        states = re.findall(r'^HELP_TEST ms=(\d+) state=(\d+) pager=(\d+)$', exit_log[hint.end():], re.M)
        check(len(states) >= 2 and states[0][1:] == ('1', '0') and states[1][1:] == ('0', '0'),
              'post-barracks hint interrupted')
        duration = int(states[1][0]) - int(states[0][0])
        check(int(hint[2]) <= duration <= int(hint[2]) + 150, f'hint duration {duration} ms')
    vehicles=Counter(re.findall(r'^VEHICLE create vcs=(\d+) ',log,re.M))
    check(all(vehicles[k] for k in ('218','252','248')) and vehicles['264']>=2,'cutscene vehicles')
    gestures=set(re.findall(r'^GESTURE \d+ v\d+ (\S+) .*active=1$',log,re.M))
    check({'jaw_test','palmupboth','jer_a1_wave','jer_a1_dive'}<=gestures,'missing gesture')
    audio=re.findall(r'^AUDIO playing (\S+)',log,re.M)
    check(all('JERA1'+s in audio for s in 'BA BB BC BD BE BF CA CB CC CD CE DM'.split()),'dialogue incomplete')
    ground={}
    for key in ['after-pass','after-exit']:
        m=re.search(r'^GROUND '+key+r' player=[^,]+,[^,]+,(\S+) z=(\S+) model=(\d+) area=(\d+) collision=1$',log,re.M)
        check(m and abs(float(m[1])-float(m[2])-1)<.08 and int(m[3])>0 and (int(m[4])>0)==(key=='after-pass'),'bad floor '+key)
        ground[key]=dict(area=int(m[4]),floor=float(m[2]),player=float(m[1]),model=int(m[3]))
    for no in (410015,410021,411070,411080,411088,413003,413007,416001,419998,419997):
        check((frames/f'{no}.bmp').stat().st_size>10000,'missing game frame')
    dest.mkdir(exist_ok=True,parents=True)
    audit=missing(src/'mission7-missing.tsv',mission,dest/'unbound.tsv')
    if mode == 'strict':
        check(not audit['thread_sites'], 'unbound mission commands in strict mode')
    result = 'PASS' if mode == 'strict' else 'EXPLORATION'
    report=dict(result=result,script_mode=mode,mode='scripted travel, original mission conditions and rewards, opening skipped',
                main_sha256=disc['sha256'],mission=mission,phases=phases,reward=50,registered='JER_A01',
                vehicles=vehicles,gestures=sorted(gestures),audio=audio,ground=ground,unbound=audit,
                objective_radii=objectives,
                opcode_status_counts_all_threads=statuses,world=world['classes'],lod_links=world['links'],
                portals=world['portals'],load_pools=dict(zip(['buildings','objects','dummies'],pools)))
    if src!=dest:
        for path in [src/'runtime.log',src/'opcodes.tsv',src/'mission7-missing.tsv',meta,*frames.glob('41*.bmp')]:
            shutil.copy2(path,dest/path.name)
    (dest/'report.json').write_text(json.dumps(report,indent=2)+'\n')
    print(result, 'JER_A01 $50, ARMYH in/out, unbound:',audit)
if __name__=='__main__':
    p=argparse.ArgumentParser()
    p.add_argument('--archived',action='store_true',help='recheck the saved run')
    if p.parse_args().archived:verify(OUT,OUT,OUT/'index.json',OUT)
    else:verify(BUILD,BUILD/'sandbox/probe',DLC/'data/maps/index.json',OUT)
