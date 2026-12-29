"""Check real command readbacks and menu cleanup. This never credits a mission."""
import argparse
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
            'STOP unsupported LCS command', 'live INITOB 0 42950',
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
            r'LCS INSTALL verified=9148 written=\d+ reused=\d+ root=.*\\update\\gtalcs',
            r'LCS RenderWare loaded txd/loadsc1\.txd', r'LCS RESULT .* restored=1 report=.+')
    path = Path(re.search(r'^LCS RESULT .* restored=1 report=(.+)$', session, re.M)[1])
    check(path.resolve().parent == (BUILD/'reports/lcs').resolve() and
          re.fullmatch(rf'{pid}-\d+\.log', path.name), 'Unexpected installer trace')
    ordered(path.read_text(encoding='utf8'), f'BUILD asi={asi} scm={SCRIPT}',
            r'resident_sha256=[a-f0-9]{64} mode=strict',
            r'SEGMENT id=0 offset=272718 size=2222 sha256=0e1484ff5fbf78e495b96541b0fa4ad7e83d2734c72ecfbef53d9511def7e326',
            'MODEL name=CHNABANKDOOR slot=578 txd=444 renderware=1',
            'UNBOUND INITOB .* op=02a0 .*', 'live INITOB 0 42950', 'RESTORED .*')


def check_vcs(log, asi):
    check(not re.search(r'^(HALT|FAILED|BLOCKED|PREVIEW|UNBOUND)\b', log, re.M),
          'Interrupted or assisted VCS trace')
    ordered(log, rf'\ABUILD asi={asi} scm={EXPECTED}', 'PACK MPACK4 VCS4 .*',
            r'resident_sha256=[0-9a-f]{64} mode=strict',
            'SA fade MAIN .* op=00c9 .* fading=1',
            r'ISOLATED .* op=005a .* clock=\d+:\d+ verified=1')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--lcs-pid', type=int, required=True)
    parser.add_argument('--install-pid', type=int)
    parser.add_argument('--vcs-log', type=Path)
    args = parser.parse_args()
    digest = sha((BUILD / 'SALF.STORIES.asi').read_bytes())
    host = (BUILD / 'sandbox/host.log').read_text(encoding='utf8', errors='replace')
    check_menu(host, args.lcs_pid, digest)
    print('LCS menu, stats, isolated commands and cleanup verified. Startup blocked at 02A0.')
    if args.install_pid:
        check_install(host, args.install_pid, digest)
        print('LCS package, streamed segment and RenderWare model read verified.')
    if args.vcs_log:
        check_vcs(args.vcs_log.read_text(encoding='utf8', errors='replace'), digest)
        print('VCS strict startup fade and isolated clock verified on the same ASI.')
