"""Project telemetry must never promote an untested build or duplicate a session."""
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from tools.Validation import progress, progress_evidence as proof


class TestProgress(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(dir=progress.BUILD)
        self.addCleanup(self.temp.cleanup)
        self.folder = Path(self.temp.name)
        self.out = self.folder / 'progress'
        self.out.mkdir()
        for target, key, value in [(proof, 'OUT', self.out), (proof, 'BUILD', self.folder),
                                   (progress, 'OUT', self.out)]:
            change = patch.object(target, key, value)
            change.start()
            self.addCleanup(change.stop)
        self.source = b'fixture'
        self.tag = 'c' * 64 + ':' + proof.sha(self.source)
        self.header = 'BUILD asi=' + self.tag.replace(':', ' scm=') + '\n'

    def test_idempotent_history(self):
        rows = []
        progress.record(rows, {'version': self.tag, 'passed': 0})
        progress.record(rows, {'version': self.tag, 'passed': 0})
        self.assertEqual(len(rows), 1)
        progress.record(rows, {'version': self.tag, 'passed': 1})
        progress.record(rows, {'version': 'new build', 'passed': 0})
        self.assertEqual([r['passed'] for r in rows], [0, 1, 0])
        self.assertEqual(sum(progress.WEIGHTS.values()), 100)

    def test_version_and_retest(self):
        old = proof.empty()
        old.update(passed=['KEY'], consecutive=1)
        history = [dict(version=self.tag, current=old, ever=old, observations={'id':'stop'})]
        tag = 'd' + self.tag[1:]
        now, ever, issues = proof.evidence(self.source, {}, tag, history)
        self.assertEqual(now, proof.empty())
        self.assertEqual(ever, old)
        self.assertFalse(issues)
        rows = [dict(key='KEY', gaps=[])]
        progress.grade(rows, now, ever, {}, {})
        self.assertEqual((rows[0]['score'], rows[0]['best'], rows[0]['action']), (25, 75, 'Retest'))
        now, _, issues = proof.evidence(self.source, {}, self.tag, history)
        self.assertEqual(now, old)
        self.assertEqual(issues, {'id':'stop'})

    def test_rotation_and_untagged_failures(self):
        disc = self.folder / 'disc'
        disc.mkdir()
        (disc / 'main.scm').write_bytes(self.source)
        log = self.folder / 'runtime.log'
        for prefix in ('', self.header * 2, self.header.replace(proof.sha(self.source), '1'*64)):
            log.write_text(prefix + 'FAULT bad command\n')
            proof.capture()
            self.assertFalse(proof.evidence(self.source, {}, self.tag, [])[2])
        log.write_text(self.header + 'FAULT bad command\n')
        proof.capture()
        proof.capture()
        log.unlink()
        self.assertEqual(len(list((self.out / 'runs').glob('*.json'))), 1)
        self.assertEqual(list(proof.evidence(self.source, {}, self.tag, [])[2].values()), ['FAULT bad command'])

    def test_archived_checkpoint_requires_full_clean_proof(self):
        folder = self.folder / 'strict-lab'
        folder.mkdir()
        path = folder / 'A.log'
        log = self.header + 'mode=strict\nREGISTER A host=A\nTEST checkpoint A bytes=123\n'
        missions = {'A': 1}
        with patch.object(proof, 'verify_story', return_value=[]) as verify:
            for invalid in (log + 'HALT command\n', log + 'PREVIEW segment=1\n',
                            log.replace('checkpoint A', 'checkpoint B'), log.replace('mode=strict', 'mode=play'),
                            log.replace(proof.sha(self.source), '1' * 64)):
                path.write_text(invalid)
                self.assertFalse(proof.evidence(self.source, missions, self.tag, [])[1]['passed'])
            path.write_text(log)
            verify.return_value = ['bad trace']
            self.assertFalse(proof.evidence(self.source, missions, self.tag, [])[1]['passed'])
            verify.return_value = []
            current, prior, _ = proof.evidence(self.source, missions, 'other', [])
            self.assertEqual(prior['passed'], ['A'])
            self.assertFalse(current['passed'])
            current, _, _ = proof.evidence(self.source, missions, self.tag, [])
            self.assertEqual(current['passed'], ['A'])
            verify.assert_called_with(log, self.source, 0, mission_map=missions)

    def test_distinct_visits_never_form_a_campaign(self):
        now = proof.empty()
        for name in ('A', 'B', 'B'):
            proof.merge(now, dict(proof.empty(), passed=[name], consecutive=1))
        self.assertEqual(now['passed'], ['A', 'B'])
        self.assertEqual(now['consecutive'], 1)

    def test_signoff_requires_strict_and_unassisted(self):
        row = dict(key='A', gaps=[])
        item = dict(stage=100, evidence='test session', assisted=True)
        with self.assertRaises(ValueError):
            progress.grade([row], proof.empty(), proof.empty(), {'A': item}, {})
        path = self.out / 'reviews.json'
        path.write_text(json.dumps({self.tag: {'A': item}}))
        with self.assertRaises(ValueError):
            progress.reviews(self.tag, {'A'})
        self.assertEqual(progress.reviews('new', {'A'}), {})

    def test_missing_scene_inventory_does_not_credit_previews(self):
        with patch.object(proof, 'inventory', side_effect=FileNotFoundError):
            rows = proof.scene_results({'A': dict(frames=99, cleared=True, natural_end=True)})
            self.assertEqual(rows, proof.empty())

    def test_scene_skip_is_separate(self):
        with patch.object(proof, 'inventory', return_value={'A': {'frames': 99}}):
            rows = proof.scene_results({'A': dict(frames=99, cleared=True, skipped=True, natural_end=True)})
            self.assertEqual(rows['skipped'], ['A'])
            self.assertEqual(rows['natural'], [])

    def test_export_failure_preserves_journal(self):
        old = self.out / 'history.jsonl'
        old.write_text('{"version":"old"}\n')
        with patch.object(progress, 'collect', return_value={}), patch.object(progress, 'workbook', side_effect=OSError):
            with self.assertRaises(OSError):
                progress.refresh()
        self.assertEqual(json.loads(old.read_text()), {'version': 'old'})
