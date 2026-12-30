"""Validate the in-engine -Smoke run without driving the desktop."""
import csv,json,re,sys
from pathlib import Path
from tools.Assets.disc import ROOT,check
def inspect(folder):
    log=(folder/'runtime.log').read_text(encoding='utf8',errors='replace')
    table=list(csv.DictReader((folder/'opcodes.tsv').open(encoding='utf8'),delimiter='\t'))
    where=folder/'sandbox/probe' if (folder/'sandbox').exists() else folder
    check(not re.search(r'^(HALT|BLOCKED|RADIO error|UNKNOWN|FAILED) ',log,re.M),'runtime stopped')
    check('SMOKE end' in log,'smoke not finished')
    check('SMOKE locations=54 checks=108' in log, 'location command checks incomplete')
    end=0
    for fragment in ['RADIO start EMOTION','SKIP pad44','RADIO stop EMOTION','OFFICE started',
                     'SKIP office','OFFICE cleared','AUDIO playing JERA1AA','SKIP pad44',
                     r'^CONTROL 1 (?:mission7|CH_JERR m=7)(?= |$)','MOVE x=0 y=-128 lock=0','CONSOLE VM ','SMOKE bike=',
                     'RADIO start FLASH','RADIO start VROCK','RADIO start NEWS_1','RADIO active NEWS_1',
                     'RADIO stop NEWS_1','RADIO start EMOTION','SMOKE bulletin resumed channel=8','SMOKE end']:
        pattern = fragment if fragment.startswith('^') else re.escape(fragment)
        event = re.compile(pattern, re.M).search(log, end)
        check(event is not None, 'missing event ' + fragment)
        end = event.end()
    check('AUDIO playing JERA1AB' not in log,'exterior skip ignored')
    stations={int(i):name for i,name,peak in re.findall(r'RADIO start \w+ channel=(\d+) source=vehicle label="([^"]+)" .*peak=(\d+)',log) if int(peak)>0}
    check(len(stations)==9,'incomplete station playback')
    played=set(re.findall(r'^RADIO active (\w+) played=',log,re.M))
    expected_stations = {'FLASH','VROCK','PARADISE','VCPR','VCFL','WAVE','FRESH','ESPANT','EMOTION'}
    check(expected_stations <= played, 'missing native radio clock')
    check(log.count('RADIO start NEWS_1 ') == 1, 'repeated news bulletin')
    # Negative IDs are references into the SCM object table.
    byid={int(i):(int(j),int(bank)) for i,j,bank in re.findall(r'^STREAM (-?\d+) => (\d+) ok img=(\d+)',log,re.M)}
    expected=int(re.search(r'^MODELS bound=(\d+)',log,re.M)[1])
    check(not re.search(r'^STREAM .* failed', log, re.M), 'model request failed')
    check(len(byid)==expected, f'model stream incomplete ({len(byid)}/{expected})')
    check(not any(bank<2 for _,bank in byid.values()),'unexpected host model fallback')
    pairs={(r['opcode'],r['status']) for r in table}
    check(not any(s in ('UNKNOWN','FAULT') for op,s in pairs),'unexpected opcode failure')
    check(('0377','MISSING') not in pairs, 'unhandled pad state during smoke test')
    for key in [('0001','VM'),('0377','HOST'),('028E','HOST'),('01F9','HOST')]:
        check(key in pairs,'unexpected opcode classification '+str(key))
    for i in (200000,210001,210002,210003,210004,210005,210006,210007):
        path=where/f'{i}.bmp'
        check(path.is_file() and path.stat().st_size>10000,'missing frame '+str(i))
    return dict(loaded=len(byid),stations=stations,opcodes={s:sum(k==s for _,k in pairs)
                for s in ('VM','HOST','MISSING','UNKNOWN','FAULT')},skips=3)
if __name__=='__main__':
    print(json.dumps(inspect(Path(sys.argv[1]) if len(sys.argv)>1 else ROOT/'build'),indent=2))
