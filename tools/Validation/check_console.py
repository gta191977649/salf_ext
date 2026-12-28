"""Check a completed -ConsoleTest run. Does not send any external input."""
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
    for phrase in ('CONSOLE VM ','CONSOLE 028E HOST','CONSOLE First: CH_JERR','CONSOLE VCS 252 -> SA 521',
                   'CONSOLE X ','Flash FM  idle','CONSOLE 0 matched','CONSOLE MAIN  mission=',
                   'CONSOLE CH_JERR  mission=7','CONSOLE Saved build/opcodes.tsv'):
        check(phrase in log,'missing response '+phrase)
    with (build/'opcodes.tsv').open(encoding='utf8') as f:
        table=list(csv.DictReader(f,delimiter='\t'))
    check({r['status'] for r in table if r['opcode']=='0377'}=={'HOST'},'incorrect export')
    check(all(row.get('severity') == '-' for row in table), 'unexpected severity in strict console test')
    data = lab / 'update/gtavcs/data'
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
    for i in range(1,20):
        frame=lab/f'probe/{310000+i}.bmp'
        check(frame.is_file() and frame.stat().st_size>10000,'missing frame '+str(i))
        shutil.copyfile(frame,out/frame.name)
    (out/'runtime.log').write_text(log,encoding='utf8')
    (out/'host.log').write_text('HOST attaching pid='+host,encoding='utf8')
    shutil.copyfile(build/'opcodes.tsv',out/'opcodes.tsv')
    result=dict(cdstream='anonymous, non-inheritable',hostPid=int(host.split()[0]),
                commands=re.findall(r'^UI_TEST enter (.*)$',log,re.M),consoleIdleLines=frames[2]['lines'],
                quickRepeats=repeats,quickFade=float(fade[1]),quickExpired=True,
                liveRows=frames[4]['rows'],missingRows=frames[8]['rows'],frozen=frames[7]['shown'],
                actualDuringFreeze=frames[7]['actual'],exported=True,closed=True)
    (out/'result.json').write_text(json.dumps(result,indent=2))
    return result
if __name__=='__main__':
    print(json.dumps(inspect(),indent=2))
