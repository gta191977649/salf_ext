"""Summarize sandbox story evidence without granting a pass to exploration or previews."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import sys

ROOT = Path(__file__).resolve().parents[2]
BUILD = ROOT / 'build'
PACK = BUILD / 'sandbox/update/gtavcs'


def inventory():
    result = {}
    for line in (PACK / 'data/cutscenes.tsv').read_text().splitlines():
        key, block, area, frames, cast = line.split()
        result[key] = dict(block=block, area=int(area), frames=int(frames), actors=int(cast))
    return result


def summary(text):
    scenes = inventory()
    missing = {}
    by_mission = {}
    expression = (r'^PREVIEW cleared=(\w+) skip=(\d+) frame=(\d+)/(\d+) skin=(\d+)/(\d+) '
                  r'missed=(\d+) audio_end=(\d+) captions=(\d+)/(\d+) area=(\d+)')
    for match in re.finditer(expression, text, re.M):
        key, *values = match.groups()
        skip, frame, last, skin, skinned, missed, sound, captions, total, area = map(int, values)
        scene = scenes[key]
        scene.update(skipped=bool(skip), cleared=True, last_frame=frame, clips=skin,
                     missed=missed, audio_end=bool(sound), captions=captions, expected_captions=total,
                     natural_end=not skip and frame == last == scene['frames']-1 and bool(sound)
                     and captions == total and area == scene['area'] and skin == skinned and not missed)
    for line in text.splitlines():
        if line.startswith(('UNBOUND ', 'UNKNOWN ', 'FAILED ', 'WARNING MISSING ', 'INFO MISSING ', 'SUSPENDED ')):
            key = re.search(r'op=([0-9a-fA-F]+)', line)
            # PS2 SCM uses bit 15 to negate the result of a predicate.
            op = f'{int(key[1], 16) & 0x7fff:04X}' if key else 'unknown'
            missing.setdefault(op, line)
            owner = re.search(r'\bm=(-?\d+)', line)
            if owner:
                by_mission.setdefault(owner[1], set()).add(op)
    passes = re.findall(r'^REGISTER (\S+)', text, re.M)
    errors = [line for line in text.splitlines() if line.startswith(('HALT ', 'RESOURCE ERROR ', 'BLOCKED '))]
    mode = next((m for m in ('strict', 'gameplay', 'exploration') if f'mode={m}' in text), 'unknown')
    captured = re.findall(r'^SEGMENT id=(\d+) ', text, re.M)
    garages = re.findall(r'^GARAGE id=(\d+) native=(\d+) ', text, re.M)
    sites = {}
    for mission, pc, opcode in re.findall(r'^\d+ \w+ m=(7|4[4-9]|5[0-4]) ip=0x([0-9a-f]+) op=([0-9a-f]{4})', text, re.M):
        sites.setdefault(mission, {})[pc] = int(opcode, 16) & 0x7fff
    visited = {key: dict(sites=len(value), opcodes=len(set(value.values()))) for key, value in sites.items()}
    played = sum(bool(i.get('natural_end')) for i in scenes.values())
    skipped = sum(bool(i.get('skipped')) for i in scenes.values())
    return dict(mode=mode, segments=list(map(int, captured)), registrations=passes, errors=errors,
                native_garages=len({g[1] for g in garages}), observed=visited,
                rewards=[int(i) for i in re.findall(r'^SCORE before=-?\d+ delta=(-?\d+) after=-?\d+$', text, re.M)],
                missing_by_segment={k: sorted(v) for k,v in by_mission.items()},
                unimplemented=missing, scene_count=len(scenes), cleared=sum('cleared' in s for s in scenes.values()),
                natural=played, skipped=skipped, mission_tunes=text.count('MISSION_TUNE complete MISCOM2'),
                map_draws=sorted(set(re.findall(r'^RADAR draw=(\w+)', text, re.M))),
                sprites=sorted(set(map(int, re.findall(r'^RADAR sprite=(\d+)', text, re.M)))),
                scenes=scenes)


def verify_story(text, source, required=2, *, leg=None, preview=False, mission_map=None, leg_map=None):
    """Require consecutive PS2 registrations and native cleanup in a single strict session."""
    failures = []
    sessions = re.findall(r'^(?:resident|scm)_sha256=(\w+) mode=(\w+)', text, re.M)
    try:
        def word(pos):
            return struct.unpack_from('<I', source, pos)[0]
        table = 8 + word(11 + word(11))
        count = word(table + 16)
        if count < 46 or count > len(source) // 4:
            return ['Invalid mission table']
        offsets = [8 + word(table + 20 + i * 4) for i in range(count)]
        if offsets[0] != 8 + word(0) or offsets != sorted(offsets) or offsets[-1] > len(source):
            return ['Invalid segment offsets']
    except struct.error:
        return ['Truncated SCM']
    if re.search(r'^SAVE TEST ', text, re.M):
        failures.append('Assisted save regressions cannot certify a strict mission run')
    if re.search(r'^ASSIST (?:kill enemy|debug) ', text, re.M):
        failures.append('Console-assisted gameplay cannot certify a strict mission run')
    if sessions != [(hashlib.sha256(source[:offsets[0]]).hexdigest(), 'strict')]:
        failures.append('Expected exactly one strict session with the original resident script')
    if re.search(r'^DEATH_ARREST |^MISSION failed |^MESSAGE M_FAIL ', text, re.M):
        failures.append('Death, arrest or mission failure in a continuous run')
    registrations = re.findall(r'^REGISTER (\S+)', text, re.M)
    story = {'JER_A01': 7, 'JER_A02': 44, 'JER_A03': 45,
             'PHI_A01': 46, 'PHI_A02': 47, 'PHI_A03': 48, 'PHI_A04': 49}
    story.update({f'MAR_A{i:02}': 49 + i for i in range(1, 6)})
    if mission_map is not None:
        # The progress inventory is derived from the original completion calls.
        # Keep the named campaign and isolated leg contracts below unchanged.
        story = mission_map
        if (required or leg or preview or not registrations or len(set(registrations)) != len(registrations)
                or not set(registrations) <= story.keys() or re.search(r'^PREVIEW ', text, re.M)):
            return failures + ['Invalid progress session']
        restores = re.findall(r'^SAVE restored .* opening=0$', text, re.M)
        if len(restores) == 1:
            leg = registrations[0]
        elif restores or re.search(r'^SAVE restored ', text, re.M) or registrations[0] != 'JER_A01':
            failures.append('Expected one checkpoint or the original opening')
    elif leg is not None:
        # Resumed and direct segment tests are separate evidence. Neither
        # qualifies as a fresh story run, even with the correct hashes.
        if leg_map is not None:
            story = leg_map
        if required or leg not in story or registrations != [leg]:
            return failures + ['Expected one selected mission registration']
        previews = re.findall(r'^PREVIEW (.*)$', text, re.M)
        if preview:
            if previews != [f'segment={story[leg]} checkpoint=disabled'] or re.search(r'^TEST checkpoint ', text, re.M):
                failures.append('Expected an isolated preview without a checkpoint')
        elif previews or not re.search(r'^SAVE restored .* opening=0$', text, re.M):
            failures.append('Expected a restored game without any direct segment starts')
    else:
        if preview or required not in (2, 3, 7):
            return failures + ['Invalid campaign verification request']
        if required == 7:
            # MAIN's unlock routine decrements Phil 4's gate after Marty 5.
            # Count the prerequisite missions and verify their original segments too.
            if set(registrations) != set(story) or registrations[-1:] != ['PHI_A04']:
                failures.append('Expected all Jerry and Phil missions plus Marty 1-5 before Phil 4')
            if 'MAR_A01' in registrations and 'PHI_A01' in registrations and (
                    registrations.index('MAR_A01') < registrations.index('PHI_A01')):
                failures.append('Marty starts after Phil 1')
        elif registrations != list(story)[:required]:
            failures.append('Expected consecutive Jerry story registrations')
        if (len(registrations) != (len(story) if required == 7 else required)
                or len(set(registrations)) != len(registrations)
                or registrations[:2] != ['JER_A01', 'JER_A02']
                or any(name not in story for name in registrations)):
            return failures + ['Missing, unexpected or duplicate story registrations']
        for prefix in ('JER', 'PHI', 'MAR'):
            chain = [key for key in story if key.startswith(prefix)]
            passed = [key for key in registrations if key.startswith(prefix)]
            if passed != chain[:len(passed)]:
                failures.append(f'Out of order story registrations for {prefix}')
    if re.search(r'^(ASSERT |FAULT |UNKNOWN |UNBOUND |SUSPENDED |FAILED |BLOCKED |HALT |FROZEN |RESOURCE ERROR |(?:WARN|WARNING|INFO) MISSING )', text, re.M):
        failures.append('Encountered an assertion, unmapped command or resource error')
    if leg is None and re.search(r'^(?:SAVE read globals=|TEST campaign resume)', text, re.M):
        failures.append('A resumed game cannot certify a fresh campaign')
    if leg is None and re.search(r'^PREVIEW ', text, re.M):
        failures.append('Preview sessions do not count')
    garage_calls = re.findall(r'^\d+ \w+ m=2 ip=0x[0-9a-f]+ op=0145 ', text, re.M)
    garages = re.findall(r'^GARAGE id=(\d+) native=(\d+) ', text, re.M)
    rebuilt = re.findall(r'^SAVE garages rebuilt=(\d+) script=\w+$', text, re.M)
    # CGarages::RestoreDefinitions executes INITGA in a private VM on load.
    # Fresh campaigns must always show the live VM's 0145 calls.
    expected = int(rebuilt[0]) if leg and len(rebuilt) == 1 and not garage_calls else len(garage_calls)
    if (not expected or expected != len(garages) or (rebuilt and (not leg or garage_calls or len(rebuilt) != 1))
            or len({g[0] for g in garages}) != len(garages) or len({g[1] for g in garages}) != len(garages)):
        failures.append('Missing or duplicate native garage allocations')
    cursor = 0
    for label in registrations:
        segment = story[label]
        if segment >= len(offsets):
            return ['Invalid story segment']
        block = re.search(rf'^SEGMENT id={segment} offset=(\d+) size=(\d+) sha256=([a-f0-9]{{64}})$',
                          text[cursor:], re.M)
        if block is None:
            failures.append(f'Missing segment {segment} in order')
            break
        offset, length = map(int, block.groups()[:2])
        end = offsets[segment + 1] if segment + 1 < len(offsets) else len(source)
        if (not length or offset != offsets[segment] or offset + length != end
                or hashlib.sha256(source[offset:offset+length]).hexdigest() != block[3]):
            failures.append(f'Original SCM digest mismatch in segment {segment}')
        cursor += block.end()
        request = re.search(rf'^\d+ \w+ m={segment} ip=0x[0-9a-f]+ op=037b \d+ "{label}" (\d+)$',
                            text[cursor:], re.M)
        if not request:
            failures.append(f'Missing completion call for {label}')
            break
        cursor += request.end()
        if int(request[1]):
            payment = re.search(r'^SCORE before=(-?\d+) delta=(-?\d+) after=(-?\d+)$', text[cursor:], re.M)
            if not payment:
                failures.append(f'Missing reward for {label}')
                break
            before, delta, after = map(int, payment.groups())
            if not delta or delta != int(request[1]) or after != before + delta:
                failures.append(f'Unexpected reward for {label}')
            cursor += payment.end()
        for pattern in (rf'^\d+ \w+ m={segment} ip=0x[0-9a-f]+ op=01eb .*"{label}"',
                        rf'^REGISTER {label} host={label}$',
                        rf'^MISSION_TUNE start MISCOM2 .* mission={segment}$',
                        r'^PROGRESS [1-9][0-9]*$',
                        rf'^MISSION cleanup {segment}$',
                        r'^MISSION_TUNE complete MISCOM2$'):
            evidence = re.search(pattern, text[cursor:], re.M)
            if evidence is None:
                failures.append(f'Missing evidence for {label} at {pattern}')
                break
            cursor += evidence.end()
    return failures


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('log', type=Path, nargs='?', default=BUILD/'runtime.log')
    parser.add_argument('--require-full-playback', action='store_true')
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--require-first-two', action='store_true',
                        help='Require the first two mission completions in one clean strict session')
    mode.add_argument('--require-first-three', action='store_true')
    mode.add_argument('--require-jerry-phil', action='store_true')
    mode.add_argument('--require-resumed', metavar='LABEL', help='Check one mission after loading a checkpoint')
    mode.add_argument('--require-preview', metavar='LABEL', help='Check an isolated segment without campaign credit')
    args = parser.parse_args()
    text = args.log.read_text(encoding='utf-8', errors='replace')
    report = summary(text)
    if args.require_resumed or args.require_preview:
        leg = args.require_resumed or args.require_preview
        report['evidence'] = 'preview' if args.require_preview else 'resumed'
        # Use the same original SCM completion inventory as the progress workbook.
        if not __package__:
            sys.path.insert(0, str(ROOT))
        from tools.Validation.progress_evidence import scan_project
        source = (PACK/'data/main.scm').read_bytes()
        report['story_failures'] = verify_story(text, source, 0, leg=leg, leg_map=scan_project(source)[0],
                                                preview=bool(args.require_preview))
    elif args.require_first_two or args.require_first_three or args.require_jerry_phil:
        report['story_failures'] = verify_story(text, (PACK/'data/main.scm').read_bytes(),
                                                7 if args.require_jerry_phil else 3 if args.require_first_three else 2)
    output = BUILD/'story-report.json'
    output.write_text(json.dumps(report, indent=2))
    print(json.dumps({k: v for k, v in report.items() if k not in ('scenes', 'unimplemented', 'missing_by_segment')},
                     ensure_ascii=True))
    print(len(report['unimplemented']), 'unimplemented opcode values. Details in', output)
    if report.get('story_failures'):
        return 1
    if args.require_full_playback and (report['errors'] or report['natural'] != 48):
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
