"""Regression checks for game verification output retention."""
import json
from pathlib import Path
import stat
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts'))
sys.path.insert(0, str(ROOT / 'tests/support'))
from game_check_output import game_check_output
from test_paths import temporary_directory


class GameCheckOutputTests(unittest.TestCase):
    def setUp(self):
        directory = temporary_directory('game-check-output')
        self.addCleanup(directory.cleanup)
        self.base = Path(directory.name).resolve()
        self.root = self.base / 'native-game'

    def test_only_the_latest_pass_and_failure_survive(self):
        for attempt in range(2):
            with game_check_output(self.root) as passed:
                (passed / 'check-results.json').write_text(str(attempt))
            with self.assertRaisesRegex(RuntimeError, 'probe'):
                with game_check_output(self.root) as failed:
                    (failed / 'build.log').write_text(str(attempt))
                    raise RuntimeError('probe')
            index = json.loads((self.root / 'runs.json').read_text())
            self.assertEqual(index, {'passed': passed.name, 'failed': failed.name})
            self.assertEqual((passed / 'check-results.json').read_text(), str(attempt))
            self.assertEqual((failed / 'build.log').read_text(), str(attempt))
            self.assertEqual({p for p in self.root.iterdir() if p.is_dir()}, {passed, failed})

    def test_evidence_survives_rotation_and_cannot_be_overwritten(self):
        evidence = self.base / 'sign-off'
        evidence.mkdir()
        with game_check_output(self.root, evidence) as output:
            report = output / 'check-results.json'
            report.write_text('retained')
        for _ in range(2):
            with game_check_output(self.root):
                pass
        with self.assertRaisesRegex(ValueError, 'new or empty'):
            with game_check_output(self.root, evidence):
                self.fail('Reused retained evidence')
        self.assertEqual(report.read_text(), 'retained')
        with self.assertRaisesRegex(ValueError, 'outside rotating'):
            with game_check_output(self.root, self.root / 'run-3' / 'evidence'):
                self.fail('Accepted evidence in a rotating folder')

    def test_superseded_read_only_failure_fixture_is_reclaimed(self):
        for _ in range(2):
            with self.assertRaisesRegex(RuntimeError, 'fixture failed'):
                with game_check_output(self.root) as output:
                    fixture = output / 'readonly-save'
                    fixture.touch()
                    fixture.chmod(stat.S_IREAD)
                    raise RuntimeError('fixture failed')
        self.assertEqual(list(self.root.glob('run-*')), [output])

    def test_interrupted_output_is_reused_and_concurrent_run_is_excluded(self):
        orphan = self.root / 'run-1'
        orphan.mkdir(parents=True)
        (orphan / 'partial').touch()
        receipt = self.root / 'build-receipt.json'
        receipt.write_text('build identity')
        with game_check_output(self.root) as output:
            self.assertFalse((output / 'partial').exists())
            with self.assertRaisesRegex(RuntimeError, 'lock'):
                with game_check_output(self.root, self.base / 'other'):
                    self.fail('A second check obtained the same build tree')
        self.assertEqual(receipt.read_text(), 'build identity')
