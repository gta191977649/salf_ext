"""Collect reproducible SCM coverage and strict, versioned runtime evidence."""
from collections import Counter, defaultdict
import io
import json
import re
import subprocess

from tools.Build.opcode_policy import read_policy
from .opcode_audit import catalog, handlers, scan, sha
from .story import BUILD, PACK, ROOT, inventory, summary, verify_story

OUT = BUILD / 'progress'


def scan_project(source):
    raw = subprocess.check_output([BUILD / 'scm.exe', 'scan', BUILD / 'disc', 'all'])
    segments, _, labels, _ = scan(io.BytesIO(raw), source)
    bindings, rules, names = handlers()[0], read_policy(), catalog()[0]
    counts = sum(segments.values(), Counter())
    missing = counts.keys() - bindings.keys()
    transfers = {2, 0x21, 0x22, 0x24, 0x25, 0x79, 0x1BA, 0x37A, 0x37B}
    terminal = {2, 0x23, 0x26, 0x5E, 0x5F}
    resident, starts, missions = {}, defaultdict(set), {}
    for line in raw.splitlines():
        tokens = line.split()
        seg = int(tokens[1][2:])
        pc, op = int(tokens[2][3:], 16), int(tokens[3][3:], 16) & 0x7FFF
        target = int(tokens[4]) if op in transfers and tokens[4].isdigit() else None
        if seg == -1:
            resident[pc] = op, target
        elif target:
            starts[seg].add(target)
            if op == 0x37B and len(tokens) == 7 and re.fullmatch(rb'"[A-Z]{3}_[ABC]\d\d"', tokens[5]):
                key = tokens[5][1:-1].decode()
                if missions.setdefault(key, seg) != seg:
                    raise ValueError('Ambiguous registration ' + key)
    if len(missions) != 59 or len(set(missions.values())) != len(missions) or len(segments) != 102:
        raise ValueError('Unexpected US SCM inventory. Check the denominator before publishing.')
    following = dict(zip(resident, list(resident)[1:]))
    impact = defaultdict(list)

    def describe(key, seg, story):
        visited, queue, shared = set(), list(starts[seg]), set()
        while queue:
            pc = queue.pop()
            if pc in visited:
                continue
            visited.add(pc)
            op, target = resident[pc]
            shared.add(op)
            if target:
                queue.append(target)
            if op not in terminal and pc in following:
                queue.append(following[pc])
        direct = segments[seg].keys() & missing
        gaps = direct | (shared & missing)
        if story:
            for op in gaps:
                impact[op].append(key)
        return dict(key=key, segment=seg, label=labels.get(seg, 'Unclassified'),
                    instructions=sum(segments[seg].values()), direct=len(direct),
                    shared=len(gaps - direct), gaps=[f'{i:04X}' for i in sorted(gaps)],
                    fatal=sum(rules[i]['severity'] == 'FATAL' for i in gaps))

    story = [describe(k, s, True) for k, s in missions.items()]
    side = [describe(f'SEG_{s}', s, False) for s in sorted(segments) if s >= 8 and s not in missions.values()]
    commands = []
    for op, count in sorted(counts.items()):
        layer, location, _ = bindings.get(op, ('Missing', '', ''))
        policy = rules.get(op, {})
        commands.append(dict(code=f'{op:04X}', command=names.get(op, policy.get('command', 'Unknown')),
                             layer=layer, sites=count, scope=policy.get('scope', ''),
                             severity=policy.get('severity', ''), missions=sorted(impact[op]),
                             source=location, reason=policy.get('reason', '')))
    return missions, story, side, commands


def empty():
    return dict(passed=[], natural=[], skipped=[], consecutive=0)


def merge(record, incoming):
    for key in ('passed', 'natural', 'skipped'):
        record[key] = sorted(set(record[key]) | set(incoming[key]))
    record['consecutive'] = max(record['consecutive'], incoming['consecutive'])


def scene_results(scenes):
    result = empty()
    try:
        expected_scenes = inventory()
    except FileNotFoundError:
        # An ISO-only installation may have no actor bindings yet.
        return result
    for name, expected in expected_scenes.items():
        row = scenes.get(name, {})
        if not row.get('cleared') or any(row.get(k) != value for k, value in expected.items()):
            continue
        if row.get('natural_end') and not row.get('skipped'):
            result['natural'].append(name)
        elif row.get('skipped'):
            result['skipped'].append(name)
    return result


def strict(text, source, missions):
    result = empty()
    if 'mode=strict' in text and '\nREGISTER ' in text and not verify_story(text, source, 0, mission_map=missions):
        result['passed'] = re.findall(r'^REGISTER (\S+)', text, re.M)
        if not re.search('^SAVE restored ', text, re.M):
            result['consecutive'] = len(result['passed'])
    return result


def identity(text):
    found = re.findall(r'^BUILD asi=([0-9a-f]{64}) scm=([0-9a-f]{64})$', text, re.M)
    return ':'.join(found[0]) if len(found) == 1 and len(re.findall('^BUILD ', text, re.M)) == 1 else None


def session(text, source, missions):
    tag = identity(text)
    if not tag or tag.split(':')[1] != sha(source):
        return None
    result = strict(text, source, missions)
    if 'PREVIEW cleared=' in text and (PACK / 'data/cutscenes.tsv').is_file():
        merge(result, scene_results(summary(text)['scenes']))
    event = re.search(r'^(?:ASSERT |FAULT |HALT |RESOURCE ERROR |FROZEN |BLOCKED ).{0,220}', text, re.M)
    events = {sha(event[0].encode())[:16]: event[0]} if event else {}
    return dict(version=tag, current=result, observations=events)


def capture():
    """Preserve small version summaries before run.ps1 rotates a log."""
    path = BUILD / 'runtime.log'
    if not path.exists():
        return
    with path.open('r', encoding='utf-8', errors='replace') as stream:
        header = stream.read(4096)
        if not identity(header):
            return
        text = header + stream.read()
    source = (BUILD / 'disc/main.scm').read_bytes()
    missions = {}
    if '\nREGISTER ' in text and 'mode=strict' in text:
        missions = scan_project(source)[0]
    run = session(text, source, missions)
    if not run or (run['current'] == empty() and not run['observations']):
        return
    folder = OUT / 'runs'
    folder.mkdir(exist_ok=True, parents=True)
    target = folder / (sha(run['version'].encode()) + '.json')
    if target.exists():
        previous = json.loads(target.read_text())
        if previous['version'] != run['version']:
            raise ValueError('Unexpected session record')
        merge(run['current'], previous['current'])
        run['observations'].update(previous['observations'])
    temp = target.with_suffix('.tmp')
    temp.write_text(json.dumps(run), encoding='ascii')
    temp.replace(target)


def evidence(source, missions, version, history):
    current, prior = empty(), empty()
    observations = {}
    for row in history:
        if row['version'].split(':')[1] != sha(source):
            continue
        merge(prior, row['ever'])
        if row['version'] == version:
            merge(current, row['current'])
            observations = row['observations'].copy()

    # Legacy campaign archive. Never infer a plugin version from a file date.
    report = BUILD / 'strict-phil/route-report.json'
    if report.exists():
        route = json.loads(report.read_text())
        if route['original_script_sha256'] != sha(source):
            raise ValueError('Unexpected campaign SCM checksum')
        for entry in route['sessions']:
            path = (ROOT / entry['log']).resolve()
            if not path.is_relative_to(BUILD) or path.suffix != '.log':
                raise ValueError('Invalid campaign path')
            if not path.exists():
                continue
            data = path.read_bytes()
            if sha(data) != entry['log_sha256']:
                raise ValueError(f'Changed campaign evidence: {path}')
            text = data.decode(errors='replace').replace('\r', '')
            proof = strict(text, source, missions)
            if not proof['passed'] or proof['passed'] != entry['registrations']:
                raise ValueError(f'Invalid campaign evidence: {path}')
            merge(prior, proof)
    for file in BUILD.glob('preview-*.json'):
        merge(prior, scene_results(json.loads(file.read_text())['scenes']))

    # A later fault in the same lab can invalidate the live trace after
    # a successful save. Revalidate whole checkpoint logs preserved before
    # the next mission. Never trim a failed trace to a passing prefix.
    for path in BUILD.glob('strict-*/*.log'):
        if path.stem not in missions or not path.is_file() or path.is_symlink():
            continue
        text = path.read_text(errors='replace', encoding='utf-8')
        if 'PREVIEW ' in text or not re.search(
                rf'^TEST checkpoint {re.escape(path.stem)} bytes=[1-9]\d*$', text, re.M):
            continue
        record = session(text, source, missions)
        if not record or record['observations'] or path.stem not in record['current']['passed']:
            continue
        merge(prior, record['current'])
        if record['version'] == version:
            merge(current, record['current'])

    runs = [json.loads(path.read_text()) for path in (OUT / 'runs').glob('*.json')]
    for name in ('previous.log', 'runtime.log'):
        path = BUILD / name
        if not path.exists():
            continue
        run = session(path.read_text(errors='replace', encoding='utf-8'), source, missions)
        if run:
            runs.append(run)
    for run in runs:
        if run['version'].split(':')[1] != sha(source):
            continue
        merge(prior, run['current'])
        if run['version'] == version:
            merge(current, run['current'])
            observations.update(run['observations'])
    merge(prior, current)
    return current, prior, observations


if __name__ == '__main__':
    capture()
