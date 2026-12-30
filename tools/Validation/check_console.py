"""Verify a console run or a single-process Stories switch. Never sends external input."""
import argparse
import hashlib
import csv,json,re,shutil
from pathlib import Path
from tools.Assets.disc import ROOT,check

def inspect():
    build=ROOT/'build'
    lab=build/'sandbox'
    host=(lab/'host.log').read_text(errors='replace').rsplit('HOST attaching pid=',1)[-1]
    log=(build/'runtime.log').read_text(encoding='utf8',errors='replace')
    check('CDSTREAM private queue installed name=NULL' in host and
          'CDSTREAM verified objectNameBytes=0 inheritable=0' in host,'missing private CdStream check')
    check('FAULT ip=' not in host and 'HOST FAIL' not in host,'host fault')
    check('UI_TEST end' in log and not re.search(r'^(HALT|BLOCKED|FAILED|UNKNOWN) ',log,re.M),'console test incomplete')
    check('UI_TEST skip all' in log and log.count('SKIP pad44')>=2 and 'SKIP office' in log,'skip incomplete')
    check(re.search(r'^CONTROL 1 CH_JERR .*ip=0x3ff36',log,re.M),'control not returned')
    data = lab / 'update/gtavcs/data'
    with (data / 'slots/models.tsv').open(encoding='utf8') as slots:
        models = {int(source): int(slot) for source, slot, kind in map(str.split, slots) if kind == 'vehicle'}
    frames={}
    for entry in re.findall(r'^UI_TEST frame=.*$',log,re.M):
        row=dict(re.findall(r'(\w+)=([-\w]+)',entry))
        frames[int(row['frame'])]={k:v if k=='tab' else int(v) for k,v in row.items()}
    check(set(frames)==set(range(1,13)),'missing UI telemetry')
    for i in (1,2,3,11):
        check(frames[i]['open'] and frames[i]['tab']=='Console','Console tab missing')
    check(frames[1]['lines']==frames[2]['lines']==0 and frames[2]['actual']>frames[1]['actual'],'auto scroll flooding')
    check(frames[3]['lines']>2 and frames[11]['lines']==2 and not frames[12]['open'],'command history, clear or close')
    for i in (4,5,6,7,9,10):
        check(frames[i]['tab']=='SCM' and frames[i]['rows']>0,'opcode table not shown')
    check(frames[5]['shown']>frames[4]['shown'],'live counter stationary')
    check(frames[6]['frozen']==frames[7]['frozen']==1 and frames[6]['shown']==frames[7]['shown'] and
          frames[6]['actual']<frames[7]['actual'],'freeze failed')
    check(frames[8]['tab']=='SCM' and frames[8]['filter']==2 and frames[8]['rows']==0 and
          'MISSING 0 | UNKNOWN 0 | FAULT 0' in log,'watch MISSING failed')
    check(frames[9]['op']==0x377 and frames[9]['rows']==1,'watch GET_PAD_STATE failed')
    check(frames[10]['rows']==frames[4]['rows'] and frames[10]['shown']>frames[7]['shown'],'live failed')
    for phrase in ('CONSOLE VM ','CONSOLE 028E HOST','CONSOLE First: CH_JERR',f'CONSOLE VCS 252 -> SA {models[252]}',
                   'CONSOLE X ','Flash FM  idle','CONSOLE 0 matched','CONSOLE MAIN  mission=',
                   'CONSOLE CH_JERR  mission=7','CONSOLE Saved build/opcodes.tsv'):
        check(phrase in log,'missing response '+phrase)
    with (build/'opcodes.tsv').open(encoding='utf8') as f:
        table=list(csv.DictReader(f,delimiter='\t'))
    check({r['status'] for r in table if r['opcode']=='0377'}=={'HOST'},'incorrect export')
    check(all(row.get('severity') == '-' for row in table), 'unexpected severity in strict console test')
    names = dict(row.split() for row in (data / 'opcodes.txt').read_text().splitlines())
    check(all(row['operation'] == names[row['opcode']] for row in table), 'incorrect command in TSV')
    for query, answer in [('op set_radio_channel', '028E HOST'),
                          ('op COMMAND_IS_HELP_MESSAGE_BEING_DISPLAYED', '0474'),
                          ('op 8474', '0474'), ('op is_pager_displayed', '0474')]:
        response = log.partition('UI_TEST enter ' + query + '\n')[2].partition('UI_TEST enter ')[0]
        check('CONSOLE ' + answer in response and names[answer[:4]] in response, 'failed lookup ' + query)
        if answer == '0474':
            check('Runtime alias: IS_PAGER_DISPLAYED' in response, 'missing PS2 pager alias')
    for command in ('warnings', 'errors', 'fatal', 'warning 00D9', 'warning add_one_off_sound'):
        check(re.search(r'^UI_TEST enter '+re.escape(command)+r'\n(?:(?!UI_TEST enter ).*\n)*?CONSOLE 0 matched$',
                        log, re.M), 'no response to '+command)
    check('CONSOLE Test and launch modes are locked.' in log, 'strict probe accepted an override')
    for event in ('first=1 console=0', 'active=1 capture=1 draft=0', 'submitted=1 lines=',
                  'tracking=425 open=0', 'cancel=1 capture=0 watch=-1 console=0',
                  'tone=3 text=', 'clear=1', 'warning=23 WARNING 0142 ', 'expired',
                  'global=2 count=23', 'global=3 count=1', 'browsing=1 rows='):
        check('QUICK_TEST ' + event in log, 'missing quick input result ' + event)
    check('CAR_TEST mapped=111\n' in log and 'CAR_TEST completed=car infernus\n' in log,
          'vehicle roster or T completion failed')
    check('CAR_TEST quick=Spawned infernus\n' in log and 'CONSOLE Spawned sanchez ' in log,
          'missing vehicle confirmation')
    check('UI_TEST enter vn SANCHZE' in log and re.search(r'^CONSOLE \d+ matches: sabre, .*Tab to cycle', log, re.M),
          'missing typo or ambiguous vehicle search')
    check('CONSOLE Unknown VCS vehicle.' in log and log.count('CONSOLE Spawned ') == 3,
          'invalid vehicle request was not rejected')
    check('UI_TEST enter car speeder\n' in log and 'CONSOLE No clear spawn point ahead.' in log,
          'boat should not spawn on dry ground')
    cars = re.findall(r'^CAR_TEST vcs=(\d+) actual=(\d+) distance=(\S+) owned=(\d+) clear=1 dz=\S+', log, re.M)
    check([(int(vcs), int(sa)) for vcs, sa, _, _ in cars] == [(270, models[270]), (205, models[205])] and
          all(3 < float(distance) < 15 and owned == '0' for _, _, distance, owned in cars),
          'wrong vehicle model, placement or mission ownership')
    placement = re.findall(r'^CAR_TEST vcs=.* ahead=(\S+) lateral=(\S+)$', log, re.M)
    check(len(placement) == 2 and all(float(a) > 3 and abs(float(b)) < .6 for a, b in placement),
          'vehicle was not parked directly ahead')
    hover = re.findall(r'^TRAINER_TEST hover (?:at|after) (\S+)$', log, re.M)
    check(len(hover) == 2 and abs(float(hover[0]) - float(hover[1])) < .01, 'flight hover drifted')
    check('CAR_TEST help=Spawned infernus\n' in log and 'TRAINER_TEST kill passed\n' in log and
          'TRAINER_TEST boxes weather time wanted health flight driver vid passed\n' in log,
          'trainer checks or native notification missing')
    check('CONSOLE Usage: kill [enemy]' in log, 'invalid kill argument accepted')
    actors = re.findall(r'^ENEMY_TEST index=\d+ ped=(\d+)$', log, re.M)
    targets = re.findall(r'^ASSIST kill enemy owner=\d+ ped=(\d+)$', log, re.M)
    check(len(actors) == 4 and sorted(targets) == sorted(actors[:3]), 'incorrect mission enemy handles')
    for editor, dead in [('F10', '1100'), ('T', '1110')]:
        states = re.findall(rf'^ENEMY_TEST input={editor} index=\d+ dead=(\d)$', log, re.M)
        check(''.join(states) == dead, f'{editor} enemy selection or death task failed')
    quick = log.partition('QUICK_TEST active=')[2]
    check('CONSOLE 028E HOST' in quick and 'CONSOLE Watch cleared' in quick, 'quick command not executed')
    hits = re.findall(r'^QUICK_TEST repeat=(\d+) text=(.*)$', quick, re.M)
    check(0 < len(hits) <= 10 and len(set(name for _, name in hits)) == len(hits), 'duplicate feed lines')
    repeats = max((int(n) for n, name in hits if 'HOST 01A9 ' in name), default=0)
    check(repeats > 1, 'live command did not coalesce')
    fade = re.search(r'^QUICK_TEST fading=(\S+)', quick, re.M)
    check(fade and 0 < float(fade[1]) < 1, 'feed did not fade before expiry')
    out=build/'console-test'
    out.mkdir(exist_ok=True)
    for i in range(1,21):
        frame=lab/f'probe/{310000+i}.bmp'
        check(frame.is_file() and frame.stat().st_size>10000,'missing frame '+str(i))
        shutil.copyfile(frame,out/frame.name)
    (out/'runtime.log').write_text(log,encoding='utf8')
    (out/'host.log').write_text('HOST attaching pid='+host,encoding='utf8')
    shutil.copyfile(build/'opcodes.tsv',out/'opcodes.tsv')
    result=dict(cdstream='anonymous, non-inheritable',hostPid=int(host.split()[0]),
                commands=re.findall(r'^UI_TEST enter (.*)$',log,re.M),consoleIdleLines=frames[2]['lines'],
                quickRepeats=repeats,quickFade=float(fade[1]),quickExpired=True,
                completed='car infernus',vehicleModels=[int(sa) for _, sa, _, _ in cars],
                liveRows=frames[4]['rows'],missingRows=frames[8]['rows'],frozen=frames[7]['shown'],
                actualDuringFreeze=frames[7]['actual'],exported=True,closed=True)
    (out/'result.json').write_text(json.dumps(result,indent=2))
    return result


def inspect_switch():
    from PIL import Image
    from tools.Validation.check_stories import ordered

    build = ROOT / 'build'
    lab = build / 'sandbox'
    host = (lab / 'host.log').read_bytes().rsplit(b'HOST attaching pid=', 1)[-1].decode('latin1')
    host = host.replace('\r\n', '\n')
    end = re.search(r'^STORIES TEST end pack=4 legs=(\d+) capture=0$', host, re.M)
    check(end and int(end[1]) >= 2 and not int(end[1]) % 2, 'Incomplete Stories switch or input still captured')
    check(not re.search(r'^(FAULT |HOST FAIL)', host, re.M), 'Host fault during Stories switch')
    legs = int(end[1])
    expected = []
    heights = []
    for leg in range(legs + 1):
        title, pack, code = ('LCS', 5, '0053') if leg % 2 else ('VCS', 4, '0028')
        roster = ('vehicles=87 infernus=142 sanchez=210 pcj600=205' if leg % 2 else
                  'vehicles=111 infernus=270 sanchez=205 pcj600=212')
        if leg == 1:
            expected.append(r'STORIES TEST cancelled pack=4 screen=\d+')
        if leg:
            expected.extend([f'STORIES TEST confirmed from={9-pack} to={pack}',
                             f'PACK defaults id={pack} .*', f'PACK world id={pack} .*',
                             f'INIT deferring {title} player until SALF restart', 'INIT restart pending=0'])
        expected.extend([f'INIT begin id={pack} scr=1 world=1',
                         f'STORIES TEST leg={leg} pack={pack} title={title} create_player={code} rows=[1-9]\\d* feed=1',
                         r'STORIES TEST CREATED [0-9A-F]{4} \w+ .*', 'STORIES TEST quick=1 capture=1',
                         f'STORIES TEST {roster} god=0 fly=0',
                         f'STORIES TEST tone=0 text={code} HOST .*CREATE_PLAYER .*',
                         'STORIES TEST tone=3 text=Stories debug probe',
                         r'STORIES TEST console=1 scm=1 visible=[1-9]\d*'])
        for index in range(1, 5):
            frame = lab / f'probe/{810000 + 10*leg + index}.bmp'
            with Image.open(frame) as image:
                width, height = image.size
                area = image.load()
                rows = [y for y in range(min(height, 64))
                        if any(area[x, y][:3] == (57, 255, 56)
                               for x in range(max(0, width - width//50 - 200), width - width//50))]
                check(len(rows) in (7, 14, 21, 28), f'Unexpected FPS glyph height in {frame.name}')
                heights.append(len(rows))
    ordered(host, *expected)
    digest = hashlib.sha256((lab / 'scripts/SALF.STORIES.asi').read_bytes()).hexdigest()
    for prefix, code in [('', '0028'), ('lcs-', '0053')]:
        log = (build / f'{prefix}runtime.log').read_text(encoding='utf8', errors='replace')
        check(f'BUILD asi={digest}' in log and not re.search(r'^(HALT|ASSERT|BLOCKED) ', log, re.M),
              f'Wrong build or script failure in {prefix}runtime.log')
        with (build / f'{prefix}opcodes.tsv').open(encoding='utf8') as data:
            ids = {row['opcode'] for row in csv.DictReader(data, delimiter='\t')
                   if row['operation'] == 'CREATE_PLAYER' and row['status'] == 'HOST'}
            check(ids == {code}, f'Incorrect {prefix}opcode export')
    return dict(hostPid=int(host.split()[0]), asi=digest, switches=legs, frames=len(heights),
                fpsGlyphHeights=sorted(set(heights)))


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--switch', action='store_true', help='Check the latest -SwitchTest LCS session')
    print(json.dumps(inspect_switch() if parser.parse_args().switch else inspect(), indent=2))
