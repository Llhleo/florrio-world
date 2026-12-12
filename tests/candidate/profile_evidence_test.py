"""Pure logic regression and fail-closed build hash gate (no game artifact in Git)."""
import importlib.util
from pathlib import Path
import unittest
spec = importlib.util.spec_from_file_location('candidate_profile', Path(__file__).resolve().parents[2] / 'tools/candidate/profile_evidence.py')
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)

class Evidence(unittest.TestCase):
    def test_exact_scoped_motifs(self):
        source = ['end','local.get 5','i32.const 12','i32.ne','br_if 0',
                  'i32.const 1200','i32.ne','br_if 0','i32.const 1200','i32.ne','br_if 0']
        self.assertEqual(module.confirm_profile(source), {'function': 2636,'version': 12,'inventoryEntries': 1200})
        for bad in (source[:-1], source + source[-3:], [s.replace('1200','1190') for s in source]):
            with self.assertRaises(ValueError):
                module.confirm_profile(bad)
    def test_wrong_artifact_never_invokes_decoder(self):
        with self.assertRaisesRegex(ValueError, 'SHA-256'):
            module.read_profile(Path(__file__).resolve(), '/no/such/program')

if __name__ == '__main__':
    unittest.main()
