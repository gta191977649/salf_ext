"""Check real command readbacks and menu cleanup. This never credits a mission."""
import argparse
import math
from pathlib import Path
import re

from tools.Assets.disc import EXPECTED, ROOT, check, sha
from tools.Installer.lcs_disc import SCRIPT

BUILD = ROOT / 'build'


def ordered(log, *patterns):
    offset = 0
    for pattern in patterns:
        match = re.search('^' + pattern + '$', log[offset:], re.M)
        check(match, 'Missing or out-of-order evidence for ' + pattern)
        offset += match.end() + 1


def check_lcs(log, pid, asi):
    ordered(log, rf'\ALCS SLUS-21423 strict startup pid={pid}',
            f'BUILD asi={asi} scm={SCRIPT}', f'scm_sha256={SCRIPT} mode=strict',
            r'665A +03A9 +VM +SCRIPT_NAME next=6664 ip=6664',
            'SA op=0431 expected=111 observed=111', 'SA op=0312 expected=171 observed=171',
            'SESSION pauseDisabled=1',
            'SESSION clockWarning=0', r'6671 +0670 +HOST +SET_CLOCK_EVENT next=6676 ip=6676',
            'SA op=01F5 expected=4 observed=4', 'SA op=016F fading=1',
            'SESSION op=0618 value=0 condition=1', 'SESSION op=0621 value=0 condition=0',
            'SESSION taxiPickups=6',
            r'67B2 +041C +VM +LOAD_AND_LAUNCH_MISSION_INTERNAL next=67B5 ip=67B5',
            r'42950 +02A0 +MISSING +CREATE_OBJECT_NO_OFFSET next=42966 ip=42950',
            r'BLOCKED INITOB ip=42950 severity=FATAL unsupported engine command after INITOB .* op=02a0 .*',
            'STOP unsupported engine command', 'missing 2a0 1', 'live INITOB 0 42950',
            'ISOLATED .* op=0170 camera=0 condition=0 branch=7b2a',
            'ISOLATED .* op=8170 camera=0 condition=1',
            'ISOLATED .* op=016f 1000 0 fading=1',
            'ISOLATED .* op=0170 camera=1 condition=1 branch=7b20',
            'ISOLATED .* op=8170 camera=1 condition=0',
            r'ISOLATED .* op=00bf .* clock=\d+:\d+ verified=1',
            r'RESTORED missions=-?\d+ progress=\S+',
            '3 SA results verified +MISSING 02A0 at 42950')


def check_menu(host, pid, asi):
    sessions = re.split(r'^HOST attaching pid=', host, flags=re.M)
    session = next((s for s in reversed(sessions[1:]) if s.startswith(f'{pid} ')), '')
    reports = re.findall(r'^LCS RESULT .* restored=1 report=(.+)$', session, re.M)
    check(len(reports) == 2 and reports[0] != reports[1], 'Expected two separate LCS reports')
    check('FRONTEND select MPACK' not in session, 'Unexpected pack activation')
    events = ['MENU select LCS verification row=[0-9]+', 'LCS return to menu cancelled=1']
    for attempt, report in enumerate(reports, 1):
        path = Path(report)
        check(path.resolve().parent == (BUILD / 'reports/lcs').resolve() and
              re.fullmatch(rf'{pid}-\d+\.log', path.name), 'Unexpected report path')
        events.extend(['MENU select LCS verification row=[0-9]+',
                       'LCS RESULT .* restored=1 report=' + re.escape(report),
                       f'LCS TEST attempt={attempt} opcodes=1 lines=11',
                       'LCS return to menu cancelled=0'])
        check_lcs(path.read_text(encoding='utf8'), pid, asi)
    ordered(session, *events, 'LCS TEST complete booted=0 selected=0 pack=0')


def check_install(host, pid, asi):
    sessions = re.split(r'^HOST attaching pid=', host, flags=re.M)
    session = next((s for s in reversed(sessions[1:]) if s.startswith(f'{pid} ')), '')
    ordered(session, r'MENU select LCS installation row=\d+', 'LCS SPLASH loadsc1 pixels=1048576',
            r'LCS INSTALL verified=12856 written=\d+ reused=\d+ root=.*\\update\\gtalcs',
            r'LCS RenderWare loaded txd/loadsc1\.txd', r'LCS RESULT .* restored=1 report=.+')
    path = Path(re.search(r'^LCS RESULT .* restored=1 report=(.+)$', session, re.M)[1])
    check(path.resolve().parent == (BUILD/'reports/lcs').resolve() and
          re.fullmatch(rf'{pid}-\d+\.log', path.name), 'Unexpected installer trace')
    ordered(path.read_text(encoding='utf8'), f'BUILD asi={asi} scm={SCRIPT}',
            r'resident_sha256=[a-f0-9]{64} mode=strict',
            r'SEGMENT id=0 offset=272718 size=2222 sha256=0e1484ff5fbf78e495b96541b0fa4ad7e83d2734c72ecfbef53d9511def7e326',
            'MODEL name=CHNABANKDOOR slot=578 txd=444 renderware=1',
            'UNBOUND INITOB .* op=02a0 .*', 'live INITOB 0 42950', 'RESTORED .*')


def check_story_splash(host, pid):
    sessions = re.split(r'^HOST attaching pid=', host, flags=re.M)
    session = next((s for s in reversed(sessions[1:]) if s.startswith(f'{pid} ')), '')
    reuse = re.search(r'^INSTALL ready title=LCS reuse=1 ms=\d+$', session, re.M)
    if reuse:
        check(not re.search(r'^(?:LCS INSTALL verified=|INSTALL \d+% (?:Checking|Verifying|Validating))',
                            session, re.M), 'Reused installation unexpectedly checked files')
        preparation = [r'INSTALL (?:session cache hit|published receipt unchanged)',
                       r'INSTALL ready title=LCS reuse=1 ms=\d+']
    else:
        preparation = ['LCS SPLASH loadsc1 pixels=1048576', r'PROBE frame ms=610001 sample=\d+ size=\d+x\d+',
                       r'LCS INSTALL verified=12856 written=\d+ reused=\d+ root=.*\\update\\gtalcs',
                       r'INSTALL ready title=LCS reuse=0 ms=\d+']
    ordered(session, r'MENU select LCS installation row=\d+', *preparation,
            r'FRONTEND select MPACK5 Liberty City Stories',
            r'SPLASH slot=[1-6] file=loadsc[1-3]\.txd selected=1 loaded=1 root=.*\\update\\gtalcs',
            r'TEST splash slot=[1-6] source=LCS pack=5',
            r'PROBE frame ms=62020[1-6] sample=\d+ size=\d+x\d+',
            r'PACK world id=5 request=DATA\\GTA\.DAT mounted=update\\gtalcs\\data\\gta\.dat mods=\d+',
            'PACK LCS bootstrap opened', 'INIT begin id=5 scr=1 world=1',
            'INIT LCS player ready')
    check(not re.search(r'^(?:TEST splash .*source=VCS|SPLASH .*root=.*\\gtavcs|HOST FAIL)', session, re.M),
          'Unexpected title texture or host failure in LCS startup')
    return session


def check_handoff(session, log, asi):
    """Check the first unassisted control request and subsequent input, never mission success."""
    ordered(session, r'PROBE schedule forward 780ms after control at ms=\d+',
            r'PROBE frame ms=199999 sample=0 size=\d+x\d+', r'PROBE frame ms=200000 sample=0 size=\d+x\d+')
    check(not re.search(r'^(FAULT|HOST FAIL)\b', session, re.M), 'Host fault in foreground session')
    check(not re.search(r'^(HALT|FAILED|BLOCKED|ASSERT|PREVIEW|UNBOUND)\b|^CUTSCENE released .* skipped=1',
                        log, re.M), 'Interrupted or assisted LCS trace')
    ordered(log, rf'\ABUILD asi={asi} scm={SCRIPT}', r'PACK LCS5 strict resident_sha256=[a-f0-9]{64}',
            r'resident_sha256=[a-f0-9]{64} mode=strict',
            r'CUTSCENE started scene=INTRO duration=\d+', 'CUTSCENE released scene=INTRO frame=3400 skipped=0',
            r'CUTSCENE started scene=HOMSWET duration=\d+', 'CUTSCENE released scene=HOMSWET frame=4450 skipped=0',
            r'CONTROL 1 VIC1 .* op=01b9 .* 1', 'PLAYER control requested=1 observed=1')
    tail = log.split('CUTSCENE released scene=HOMSWET', 1)[1].split('PLAYER control requested=1 observed=1', 1)[1]
    number = r'-?\d+(?:\.\d+)?'
    point = rf'({number}),({number}),({number})'
    ground = re.search(rf'^GROUND handoff player={point} z=({number}) model=[1-9]\d* area=0 collision=1$',
                       tail, re.M)
    check(ground and 0 < float(ground[3])-float(ground[4]) < 2, 'Player is not on exterior collision')
    start = re.search(rf'^MOVE x=0 y=-128 lock=0 player={point}$', tail[ground.end():], re.M)
    check(start, 'Forward input missing or locked')
    stop = re.search(rf'^MOVE x=0 y=0 lock=0 player={point}$', start.string[start.end():], re.M)
    check(stop, 'Input release missing or locked')
    a, b = (tuple(map(float, match.groups())) for match in (start, stop))
    distance = math.dist(a[:2], b[:2])
    check(distance > .1 and abs(b[2]-a[2]) < 1, 'No grounded horizontal movement')
    scheduled = int(re.search(r'PROBE schedule forward 780ms after control at ms=(\d+)', session)[1])
    ticks = [int(ms) for ms in re.findall(r'^TICK ms=(\d+) .* padlock=0 ', tail, re.M)]
    check(any(scheduled <= ms < scheduled+2000 for ms in ticks) and
          any(scheduled+2780 <= ms <= scheduled+5000 for ms in ticks), 'Probe and runtime clocks disagree')
    return distance


def check_vcs(log, asi):
    check(not re.search(r'^(HALT|FAILED|BLOCKED|PREVIEW|UNBOUND)\b', log, re.M),
          'Interrupted or assisted VCS trace')
    ordered(log, rf'\ABUILD asi={asi} scm={EXPECTED}', 'PACK MPACK4 VCS4 .*',
            r'resident_sha256=[0-9a-f]{64} mode=strict',
            'SA fade MAIN .* op=00c9 .* fading=1',
            r'ISOLATED .* op=005a .* clock=\d+:\d+ verified=1')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--lcs-pid', type=int)
    parser.add_argument('--handoff', action='store_true', help='Require natural release and grounded forward input')
    parser.add_argument('--install-pid', type=int)
    parser.add_argument('--story-pid', type=int, help='Foreground -LcsStoryTest -Probe session')
    parser.add_argument('--vcs-log', type=Path)
    args = parser.parse_args()
    if args.handoff and not args.story_pid:
        parser.error('--handoff requires --story-pid')
    if not any((args.lcs_pid, args.story_pid, args.install_pid, args.vcs_log)):
        parser.error('Select at least one session')
    digest = sha((BUILD / 'SALF.STORIES.asi').read_bytes())
    host = (BUILD / 'sandbox/host.log').read_text(encoding='utf8', errors='replace')
    if args.lcs_pid:
        check_menu(host, args.lcs_pid, digest)
        print('LCS menu, stats, isolated commands and cleanup verified. Startup blocked at 02A0.')
    if args.story_pid:
        session = check_story_splash(host, args.story_pid)
        if args.handoff:
            trace = (BUILD / 'lcs-runtime.log').read_text(encoding='utf8', errors='replace')
            distance = check_handoff(session, trace, digest)
            print(f'LCS natural control release and {distance:.2f} units of movement verified.')
        print('LCS startup path, game splash, MPACK5 and native player initialization verified.')
    if args.install_pid:
        check_install(host, args.install_pid, digest)
        print('LCS package, streamed segment and RenderWare model read verified.')
    if args.vcs_log:
        check_vcs(args.vcs_log.read_text(encoding='utf8', errors='replace'), digest)
        print('VCS strict startup fade and isolated clock verified on the same ASI.')
