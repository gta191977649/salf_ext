"""Offline SALF.STORIES scorecard for VCS. Run through ninja progress."""
from datetime import datetime, timezone
import json
import os
from pathlib import Path
import statistics
import subprocess
import tempfile

from .opcode_audit import sha
from .progress_assets import measure
from .progress_evidence import OUT, evidence, scan_project
from .story import BUILD, PACK

BOOK = 'SALF-STORIES-Progress.xlsx'
STAGES = {0: 'Not Started', 10: 'Decoded', 25: 'Opcodes Ready', 40: 'Assets Ready',
          55: 'Playable', 75: 'Strict Passed', 90: 'Regression Passed', 100: 'Verified'}
WEIGHTS = {'Story Missions': 30, 'SCM Engine': 15, 'World & Map': 12, 'Vehicles': 8,
           'Characters & Animation': 8, 'Side Missions & Empire': 7, 'Cutscenes': 6,
           'Audio': 5, 'Save & Load': 4, 'Graphics & Weather': 3, 'SALF Integration': 2}
mean = statistics.mean


def reviews(version, known):
    path = OUT / 'reviews.json'
    if not path.exists():
        return {}
    entries = json.loads(path.read_text('utf-8-sig')).get(version, {})
    for key, entry in entries.items():
        if key not in known or not entry['evidence'].strip():
            raise ValueError('Review needs a known key and evidence: ' + key)
        if key in WEIGHTS:
            if entry['stage'] != 100 or key in ('Story Missions', 'Side Missions & Empire', 'Cutscenes'):
                raise ValueError('Unsupported module signoff: ' + key)
        elif entry['stage'] not in (40, 55, 75, 90, 100):
            raise ValueError('Invalid review stage: ' + key)
        if entry['stage'] > 75 and entry.get('assisted') is not False:
            raise ValueError('Unassisted evidence required: ' + key)
    return entries


def grade(rows, current, prior, approvals, previous, side=False):
    for row in rows:
        key = row['key']
        review = approvals.get(key, {})
        stage = review.get('stage', 0)
        passed = key in current['passed'] if not side else stage >= 75
        if not side and stage >= 75 and not passed:
            raise ValueError('No matching strict registration for ' + key)
        score = max(10 if row['gaps'] else 25, stage, 75 if passed else 0)
        best = max(score, previous.get(key, 0), 75 if key in prior['passed'] else 0)
        row.update(score=score, best=best, status=STAGES[score], passed=passed,
                   action='Retest' if best > score else 'Review gaps' if row['gaps'] else
                   'Verified' if score == 100 else 'Validate', evidence=review.get('evidence', ''))


def record(history, snapshot):
    if history and snapshot == {k: v for k, v in history[-1].items() if k != 'utc'}:
        return
    history.append(dict(utc=datetime.now(timezone.utc).isoformat(timespec='seconds'), **snapshot))


def collect(history):
    source = (BUILD / 'disc/main.scm').read_bytes()
    if source != (PACK / 'data/main.scm').read_bytes():
        raise ValueError('Installed MAIN.SCM differs from the scanned original')
    plugin = sha((BUILD / 'SALF.STORIES.asi').read_bytes())
    version = plugin + ':' + sha(source)
    missions, story, side, commands = scan_project(source)
    current, prior, observations = evidence(source, missions, version, history)
    assets, audio, vehicles, scenes, ratios, failures = measure(current, prior)
    approvals = reviews(version, WEIGHTS.keys() | {r['key'] for r in story + side})
    previous = history[-1] if history else {}
    for rows in (story, side):
        grade(rows, current, prior, approvals, previous.get('best', {}), rows is side)
    bound = sum(c['layer'] != 'Missing' for c in commands)
    fatal = sum(c['layer'] == 'Missing' and c['severity'] == 'FATAL' for c in commands)
    checks = {
        'Story Missions': (mean(r['score'] for r in story) / 100, 'Mean of individual mission stages'),
        'SCM Engine': (bound / len(commands), 'Distinct bound commands / used commands'),
        'World & Map': (ratios['World files'], 'World, rooms, radar and water files'),
        'Vehicles': (ratios['Vehicle roster'], 'Source roster with IDE, DFF and TXD'),
        'Characters & Animation': (mean(ratios[k] for k in ('Ped roster', 'Weapon roster', 'Ped animation')),
                                   'Ped and weapon pairs, animation file'),
        'Side Missions & Empire': (mean(r['score'] for r in side) / 100, 'Mean stage of non-story activity segments'),
        'Cutscenes': (mean((ratios['Scene packages'], mean(r['natural'] for r in scenes))),
                      'Half packages, half natural playback'),
        'Audio': (mean(ratios[r['name']] for r in audio), 'Streams, waves, index, SFX and tune'),
        'Save & Load': (ratios['Slot tests'], 'Offline isolation and slot tests'),
        'Graphics & Weather': (ratios['Weather tables'], 'Weather and timecycle receipt sizes'),
        'SALF Integration': (ratios['Runtime package'], 'Core receipt and complete runtime package')
    }
    modules = []
    for key, weight in WEIGHTS.items():
        score, basis = checks[key]
        if key not in ('Story Missions', 'Side Missions & Empire', 'Cutscenes'):
            score *= 1 if key in approvals else .5
            basis += ' + signed off' if key in approvals else ' (50% cap)'
        modules.append(dict(name=key, weight=weight / 100, score=score, basis=basis,
                            peak=max(score, previous.get('peaks', {}).get(key, 0))))
    issues = [dict(type='Offline failure', key=k, detail=v) for k, v in failures.items()]
    issues.extend(dict(type='Runtime stop', key=k, detail=v) for k, v in observations.items())
    blockers = len(issues)
    for row in story + side:
        if row['action'] == 'Retest':
            issues.append(dict(type='Retest', key=row['key'], detail=STAGES[row['best']] + ' in earlier evidence'))
    for row in scenes:
        if row['ever'] and not row['natural']:
            issues.append(dict(type='Retest', key=row['key'], detail='Natural playback on an earlier run'))
    overall = sum(m['weight'] * m['score'] for m in modules)
    snapshot = dict(version=version, schema=1, overall=overall, bound=bound, used=len(commands), fatal=fatal,
                    blockers=blockers, current=current, ever=prior, observations=observations, checks=ratios,
                    scores={m['name']: m['score'] for m in modules}, peaks={m['name']: m['peak'] for m in modules},
                    best={r['key']: r['best'] for r in story + side}, approvals=approvals,
                    stages={r['key']: r['score'] for r in story + side})
    record(history, snapshot)
    if len(history) > 1:
        last = history[-2]
        for key, old in last['checks'].items():
            if key in ratios and ratios[key] < old and key not in failures:
                issues.append(dict(type='Coverage drop', key=key, detail=f'{old:.1%} to {ratios[key]:.1%}'))
        if bound < last['bound']:
            issues.append(dict(type='Coverage drop', key='SCM Engine', detail=f"{last['bound']} to {bound} bindings"))
    return dict(snapshot=history[-1], modules=modules, story=story, side=side, opcodes=commands, assets=assets,
                audio=audio, vehicles=vehicles, scenes=scenes, issues=issues)


def node_root():
    override = os.environ.get('SALF_PROGRESS_NODE')
    roots = [Path(override)] if override else [
        Path.home() / '.cache/codex-runtimes/codex-primary-runtime/dependencies/node']
    if not override and os.name == 'nt':
        folder = subprocess.check_output(['powershell.exe', '-NoProfile', '-Command',
            '(Get-AppxPackage -Name OpenAI.CodexPrimaryRuntime* | Sort-Object Version -Descending | '
            'Select-Object -First 1).InstallLocation'], text=True).strip()
        if folder:
            roots.insert(0, Path(folder) / 'dependencies/node')
    for root in roots:
        if (root / 'node_modules/@oai/artifact-tool').is_dir() and (root / 'bin/node.exe').is_file():
            return root
    raise RuntimeError('Set SALF_PROGRESS_NODE to the runtime containing bin/node.exe and node_modules/@oai/artifact-tool')


def workbook(stage):
    node = node_root()
    junction = stage / 'node_modules'
    script = stage / 'progress_workbook.mjs'
    script.write_bytes(Path(__file__).with_name(script.name).read_bytes())
    subprocess.run(['powershell.exe', '-NoProfile', '-Command',
                    "$ErrorActionPreference='Stop'; New-Item -ItemType Junction -Path $env:LINK_DIR "
                    "-Target $env:MODULE_DIR | Out-Null"], check=True,
                   env=dict(os.environ, LINK_DIR=str(junction), MODULE_DIR=str(node / 'node_modules')))
    try:
        subprocess.run([node / 'bin/node.exe', script, BOOK], check=True, cwd=stage)
    finally:
        junction.rmdir()


def refresh():
    journal = OUT / 'history.jsonl'
    history = [json.loads(s) for s in journal.read_text('utf-8').splitlines()] if journal.exists() else []
    count = len(history)
    data = collect(history)
    with tempfile.TemporaryDirectory(dir=OUT) as temp:
        stage = Path(temp)
        (stage / 'current.json').write_text(json.dumps(data, ensure_ascii=False, indent=1), 'utf-8')
        (stage / journal.name).write_text(''.join(json.dumps(r, separators=(',', ':')) + '\n'
                                                  for r in history), 'utf-8')
        workbook(stage)
        # Publish the workbook first. An Excel lock must not advance the journal.
        for name in (BOOK, 'current.json', journal.name):
            os.replace(stage / name, OUT / name)
    s = data['snapshot']
    print(f"Build {s['version'][:12]} | weighted {s['overall']:.2%} | strict {len(s['current']['passed'])}"
          f"/{len(data['story'])} | historical {len(s['ever']['passed'])} | bound {s['bound']}/{s['used']}"
          f" | stops/check failures {s['blockers']} | history {len(history)} (+{len(history)-count})")
    print(OUT / BOOK)


if __name__ == '__main__':
    import msvcrt
    OUT.mkdir(parents=True, exist_ok=True)
    with (OUT / '.lock').open('a+b') as lock:
        msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
        refresh()
