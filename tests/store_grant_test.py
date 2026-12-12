import json
import sqlite3
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SCRIPT = ROOT / "tools/store/grant.py"


class StoreGrantTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.db = Path(temp.name) / "guest.sqlite"
        with sqlite3.connect(self.db) as db:
            db.executescript("""
                CREATE TABLE guests(token TEXT PRIMARY KEY);
                CREATE TABLE profiles(account TEXT PRIMARY KEY, version INTEGER, experience INTEGER);
                CREATE TABLE inventory(account TEXT,type INTEGER,rarity INTEGER,count INTEGER,
                                       PRIMARY KEY(account,type,rarity));
                INSERT INTO guests VALUES('secret-one'),('secret-two');
                INSERT INTO profiles VALUES('secret-one',7,0),('secret-two',9,0);
                INSERT INTO inventory VALUES('secret-one',1,1,55),('secret-two',1,1,33);
            """)

    def run_cli(self, *options):
        return subprocess.run([sys.executable, SCRIPT, "--db", self.db, *options],
                              capture_output=True, text=True, cwd=ROOT)

    def query(self, query):
        with sqlite3.connect(self.db) as db:
            return db.execute(query).fetchall()

    def test_dry_run_default_and_an_opt_in_idempotent_grant(self):
        args = ("1", "--types", "1", "--rarity-min", "1", "--rarity-max", "2",
                "--count", "20", "--level", "25")
        preview = self.run_cli(*args)
        self.assertEqual(preview.returncode, 0, preview.stderr)
        self.assertFalse(json.loads(preview.stdout)["applied"])
        self.assertEqual(self.query("SELECT count(*) FROM inventory"), [(2,)])
        result = self.run_cli(*args, "--apply")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertTrue(json.loads(result.stdout)["applied"])
        self.assertNotIn("secret", result.stdout + result.stderr)
        self.assertEqual(self.query("SELECT type,rarity,count FROM inventory WHERE account='secret-one' ORDER BY rarity"),
                         [(1, 1, 55), (1, 2, 20)])
        self.assertEqual(self.query("SELECT version FROM profiles ORDER BY version"), [(8,), (9,)])
        self.assertGreater(self.query("SELECT experience FROM profiles WHERE account='secret-one'")[0][0], 0)
        self.assertFalse(json.loads(self.run_cli(*args, "--apply").stdout)["applied"])

    def test_rejects_unknown_ids_and_unsupported_rarities(self):
        self.assertNotEqual(self.run_cli("200", "--level", "2", "--apply").returncode, 0)
        self.assertNotEqual(self.run_cli("1", "--types", "4", "--rarity-min", "2",
                                        "--rarity-max", "2", "--apply").returncode, 0)
        self.assertEqual(self.query("SELECT count(*) FROM inventory"), [(2,)])


if __name__ == "__main__":
    unittest.main()
