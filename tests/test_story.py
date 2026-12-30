"""Reject invalid story evidence independently of the in-game driver."""
import hashlib
import struct
import unittest

from tools.Validation.check_mission import check_execution
from tools.Validation.check_stories import SCRIPT, check_handoff
from tools.Validation.story import verify_story


from tools.Validation.check_scripted_shots import inspect as inspect_shots


class TestLcsHandoff(unittest.TestCase):
    session = """PROBE schedule forward 780ms after control at ms=7000
PROBE frame ms=199999 sample=0 size=800x600
PROBE frame ms=200000 sample=0 size=800x600
"""
    trace = f"""BUILD asi=current scm={SCRIPT}
PACK LCS5 strict resident_sha256={'a'*64}
resident_sha256={'a'*64} mode=strict
CUTSCENE started scene=INTRO duration=1
CUTSCENE released scene=INTRO frame=3400 skipped=0
CUTSCENE started scene=HOMSWET duration=1
CUTSCENE released scene=HOMSWET frame=4450 skipped=0
CONTROL 1 VIC1 m=9 ip=0x1 op=01b9 $536=0 1
PLAYER control requested=1 observed=1
GROUND handoff player=1,2,3 z=2 model=123 area=0 collision=1
TICK ms=7100 threads=1 padlock=0 pos=1,2,3
MOVE x=0 y=-128 lock=0 player=1,2,3
MOVE x=0 y=0 lock=0 player=4,6,3
TICK ms=10000 threads=1 padlock=0 pos=4,6,3
"""

    def test_first_steerable_frame(self):
        self.assertEqual(check_handoff(self.session, self.trace, 'current'), 5)
        for before, after in [('skipped=0', 'skipped=1'), ('observed=1', 'observed=0'),
                              ('model=123', 'model=0'), ('area=0', 'area=2'), ('z=2', 'z=-50'),
                              ('4,6,3', '1,2,3'), ('4,6,3', '4,6,-50'), ('ms=7100', 'ms=5000'),
                              ('asi=current', 'asi=old'), ('lock=0', 'lock=32')]:
            with self.subTest(after=after), self.assertRaises(ValueError):
                check_handoff(self.session, self.trace.replace(before, after), 'current')
        with self.assertRaises(ValueError):
            check_handoff(self.session, self.trace + 'HALT unknown opcode', 'current')


class TestScriptedShots(unittest.TestCase):
    trace = """TEST observe shots=1
SHOT at 123 eye=1,2,3 blend=0
GESTURE 5 v15 idle_taxi blend=1 active=1
TEST shot ms=130 camera=1,2,3 requested=1,2,3 aim=2,3,4 mode=15 player=0,0,0 ped5=2,3,4
TEST shot end TEST m=1 ip=0xab op=01cf
TEST shot ms=640 camera=8,8,8 requested=1,2,3 aim=2,3,4 mode=18 player=1,2,3 car=11
"""

    def test_ignore_old_eye_after_restore(self):
        result = inspect_shots(self.trace)
        self.assertEqual(result['samples'], 1)
        self.assertEqual(result['vehicle_samples'], 1)
        self.assertEqual(result['ped_handles'], 1)
        self.assertEqual(result['gestures'], 1)

    def test_fixed_vehicle_uses_new_source(self):
        trace = self.trace + """TEST fixed entity ms=700 eye=4,5,6 target=11
TEST shot ms=780 camera=4,5,6 requested=1,2,3 aim=2,3,4 mode=15 player=1,2,3 car=11
"""
        self.assertEqual(inspect_shots(trace)['entity_samples'], 1)
        for key, replacement in [('camera=4,5,6', 'camera=1,2,3'), ('mode=15', 'mode=18'),
                                 ('target=11', 'target=0')]:
            with self.subTest(field=key), self.assertRaises(ValueError):
                inspect_shots(trace.replace(key, replacement))

    def test_reject_broken_shot(self):
        for old, new in [('active=1', 'active=0'), ('ms=130', 'ms=10'),
                         ('camera=1,2,3', 'camera=2,2,3'), ('ped5=2,3,4', 'ped5=nan,3,4'),
                         ('ped5=2,3,4', 'ped5=2,3,4 v15=1,nan'),
                         ('TEST shot end', 'SKIP pad'), ('TEST shot end', 'ASSERT FAULT')]:
            with self.subTest(replacement=new), self.assertRaises(ValueError):
                inspect_shots(self.trace.replace(old, new))


class TestStoryEvidence(unittest.TestCase):
    def setUp(self):
        # Tiny synthetic SCM container for testing the verifier's offset checks.
        source = bytearray(384)
        for pos, value in ((0, 296), (11, 12), (23, 24), (48, 46)):
            struct.pack_into('<I', source, pos, value)
        struct.pack_into('<46I', source, 52, *range(296, 342))
        self.source = source
        resident = hashlib.sha256(source[:304]).hexdigest()
        lines = [f'resident_sha256={resident} mode=strict']
        lines += ['0 INITGA m=2 ip=0x10 op=0145 0', 'GARAGE id=0 native=0 type=1']
        for i, name in ((7, 'JER_A01'), (44, 'JER_A02')):
            start = 304 + i
            digest = hashlib.sha256(source[start:start + 1]).hexdigest()
            lines.extend([f'SEGMENT id={i} offset={start} size=1 sha256={digest}',
                          f'100 CH_JERR m={i} ip=0x1100 op=037b 100 "{name}" 20',
                          'SCORE before=10 delta=20 after=30',
                          f'100 CH_JERR m={i} ip=0x1234 op=01eb @46="{name}"',
                          f'REGISTER {name} host={name}',
                          f'MISSION_TUNE start MISCOM2 duration=4032 mission={i}',
                          'PROGRESS 1', f'MISSION cleanup {i}', 'MISSION_TUNE complete MISCOM2'])
        self.trace = '\n'.join(lines) + '\n'

    def test_consecutive(self):
        self.assertEqual(verify_story(self.trace, self.source), [])

    def test_progress_registration_contract(self):
        from tools.Validation.progress_evidence import strict
        ids = {'JER_A01': 7, 'JER_A02': 44}
        self.assertEqual(strict(self.trace, self.source, ids)['consecutive'], 2)
        resumed = 'SAVE restored cash=0 area=0 mission=NONE control=1 opening=0\n' + self.trace
        result = strict(resumed, self.source, ids)
        self.assertEqual(result['consecutive'], 0)
        self.assertEqual(result['passed'], list(ids))
        for bad in ('PREVIEW segment=7 checkpoint=disabled\n' + self.trace,
                    self.trace + 'ASSIST debug fly value=0\n',
                    self.trace + 'ASSIST kill enemy owner=1 ped=7\n',
                    self.trace + 'SAVE TEST approaching id=123\n',
                    self.trace.replace('mode=strict', 'mode=gameplay'),
                    self.trace.replace('MISSION cleanup 44', ''),
                    self.trace + 'ASSERT crash\n', self.trace * 2):
            self.assertFalse(strict(bad, self.source, ids)['passed'])

    def test_extended_story_requires_real_evidence(self):
        # More entries fit in the unused tail of the synthetic mission table.
        source = self.source.copy()
        struct.pack_into('<I', source, 48, 56)
        struct.pack_into('<10I', source, 236, *range(342, 352))
        trace = self.trace.replace(hashlib.sha256(self.source[:304]).hexdigest(),
                                   hashlib.sha256(source[:304]).hexdigest())
        route = [(45, 'JER_A03'), (46, 'PHI_A01'), (47, 'PHI_A02'), (48, 'PHI_A03')]
        route.extend((49 + j, f'MAR_A{j:02}') for j in range(1, 6))
        route.append((49, 'PHI_A04'))
        for i, label in route:
            start = 304 + i
            digest = hashlib.sha256(source[start:start + 1]).hexdigest()
            reward = 0 if i == 45 else 12
            trace += (f'SEGMENT id={i} offset={start} size=1 sha256={digest}\n'
                      f'105 TEST m={i} ip=0x1200 op=037b 100 "{label}" {reward}\n')
            if reward:
                trace += 'SCORE before=12 delta=12 after=24\n'
            trace += (f'110 TEST m={i} ip=0x1234 op=01eb @1="{label}"\n'
                      f'REGISTER {label} host={label}\n'
                      f'MISSION_TUNE start MISCOM2 duration=4000 mission={i}\n'
                      f'PROGRESS 1\nMISSION cleanup {i}\nMISSION_TUNE complete MISCOM2\n')
            if i == 45:
                self.assertEqual(verify_story(trace, source, 3), [])
                self.assertTrue(verify_story(trace.replace('cleanup 45', 'cleanup 44'), source, 3))
                self.assertTrue(verify_story(trace + 'ASSERT FAULT\n', source, 3))
        self.assertEqual(verify_story(trace, source, 7), [])
        skipped = trace[:trace.index('SEGMENT id=50 ')] + trace[trace.index('SEGMENT id=49 '):]
        self.assertTrue(verify_story(skipped, source, 7))
        self.assertTrue(verify_story(trace.replace('MAR_A05', 'MAR_A04'), source, 7))
        self.assertTrue(verify_story(trace + 'PREVIEW segment=49\n', source, 7))
        self.assertTrue(verify_story(trace.replace('PHI_A02', 'PHI_A03'), source, 7))
        self.assertTrue(verify_story(trace.replace('delta=12', 'delta=9'), source, 7))

    def test_separate_mission_evidence(self):
        trace = self.trace[:self.trace.index('SEGMENT id=44 ')]
        restored = 'SAVE restored cash=0 area=0 mission=NONE control=1 opening=0\n' + trace
        preview = 'PREVIEW segment=7 checkpoint=disabled\n' + restored
        self.assertEqual(verify_story(restored, self.source, 0, leg='JER_A01'), [])
        self.assertEqual(verify_story(preview, self.source, 0, leg='JER_A01', preview=True), [])
        self.assertTrue(verify_story(preview, self.source, 0, leg='JER_A01'))
        self.assertTrue(verify_story(restored, self.source, 0, leg='JER_A01', preview=True))
        self.assertTrue(verify_story(preview + 'TEST checkpoint saved\n', self.source, 0, leg='JER_A01', preview=True))
        self.assertTrue(verify_story(preview.replace('segment=7', 'segment=44'), self.source, 0,
                                     leg='JER_A01', preview=True))
        self.assertTrue(verify_story(preview, self.source, 3, leg='JER_A01', preview=True))

    def test_mission_modes(self):
        clean = {'VM', 'HOST'}
        self.assertEqual(check_execution(self.trace, clean), 'strict')
        with self.assertRaises(ValueError):
            check_execution(self.trace + 'ASSIST debug god value=1\n', clean)
        with self.assertRaises(ValueError):
            check_execution(self.trace + 'ASSIST kill enemy owner=1 ped=7\n', clean)
        self.assertEqual(check_execution(self.trace.replace('strict', 'exploration'), clean | {'MISSING'}),
                         'exploration')
        for status in ('MISSING', 'FAULT', 'UNKNOWN'):
            with self.assertRaises(ValueError):
                check_execution(self.trace, clean | {status})
        for bad in (self.trace.replace('strict', 'gameplay'), self.trace + 'SUSPENDED WORKER\n',
                    self.trace + 'WARNING MISSING WORKER\n', self.trace + 'INFO MISSING WORKER\n',
                    self.trace + 'UNBOUND WORKER\n', self.trace + 'ASSERT MISSING\n'):
            with self.assertRaises(ValueError):
                check_execution(bad, clean)

    def test_reject_invalid_runs(self):
        for bad in (self.trace * 2, self.trace.replace('strict', 'exploration'),
                    self.trace.replace('strict', 'gameplay'), self.trace + 'SUSPENDED WORKER\n',
                    self.trace + 'WARNING MISSING WORKER\n', self.trace + 'INFO MISSING WORKER\n',
                    self.trace.replace('op=0145', 'op=ffff'),
                    self.trace.replace('op=01eb', 'op=037b'),
                    self.trace.replace('offset=311', 'offset=312'),
                    self.trace.replace('after=30', 'after=31'),
                    self.trace.replace('delta=20 after=30', 'delta=10 after=20'),
                    self.trace.replace('PROGRESS 1', 'PROGRESS 0'),
                    self.trace.replace('cleanup 7', 'cleanup 44'),
                    self.trace.replace('host=JER_A02', 'host=JER_A01'),
                    self.trace.replace('complete MISCOM2', 'aborted'),
                    self.trace + 'UNBOUND MAIN\n', self.trace + 'ASSERT MISSING\n',
                    'SAVE read globals=32 restart=MAIN\n' + self.trace,
                    self.trace + 'DEATH_ARREST mission=44\n', self.trace + 'PREVIEW cleared=x\n'):
            with self.subTest(bad=bad):
                self.assertTrue(verify_story(bad, self.source))

    def test_source_must_match(self):
        for pos in (240, 311, 348):
            changed = self.source.copy()
            changed[pos] ^= 1
            self.assertTrue(verify_story(self.trace, changed))
        self.assertTrue(verify_story(self.trace, b''))
