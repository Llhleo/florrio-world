import os
from pathlib import Path
import sqlite3
import struct
import tempfile
import unittest
from grant_owner_equipment import APP_ID, FORMAT, grant

CATALOG = Path(__file__).resolve().parents[2] / "data/catalog/catalog.json"


class GrantTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.db = Path(self.tmp.name) / "cf6185d2-preview.sqlite3"
        with sqlite3.connect(self.db) as c:
            c.executescript(f"""
                PRAGMA application_id={APP_ID};
                PRAGMA user_version=1;
                CREATE TABLE cf_preview_guest(slot PRIMARY KEY, digest, actor);
                CREATE TABLE cf_preview_progress(slot PRIMARY KEY, counts);
                INSERT INTO cf_preview_guest VALUES(1,'untouched',x'face');
            """)
        os.chmod(self.db, 0o600)

    def progress(self):
        with sqlite3.connect(self.db) as c:
            self.assertEqual(c.execute("SELECT digest,actor FROM cf_preview_guest").fetchone(),
                             ("untouched", b"\xfa\xce"))
            row = c.execute("SELECT counts FROM cf_preview_progress").fetchone()
        return struct.unpack(FORMAT, row[0]) if row else None

    def test_dry_run_grant_and_repeat_without_progress(self):
        grant(self.db, CATALOG, False)
        self.assertIsNone(self.progress())
        grant(self.db, CATALOG, True)
        first = self.progress()
        self.assertEqual(sum(v == 20 for v in first[:1200]), 1030)
        self.assertFalse(any(first[1200:]))
        grant(self.db, CATALOG, True)
        self.assertEqual(first, self.progress())

    def test_existing_ownership_and_gallery(self):
        current = [0] * 1880
        current[10] = 35  # Basic Common
        current[1208] = 47
        with sqlite3.connect(self.db) as c:
            c.execute("INSERT INTO cf_preview_progress VALUES(1,?)", (struct.pack(FORMAT, *current),))
        grant(self.db, CATALOG, True)
        result = self.progress()
        self.assertEqual(result[10], 35)
        self.assertEqual(result[1208], 47)
        self.assertFalse(any(result[:10]))
        self.assertFalse(any(result[1190:1200]))

    def test_wrong_schema_refused(self):
        with sqlite3.connect(self.db) as c:
            c.execute("PRAGMA application_id=123")
        with self.assertRaises(AssertionError):
            grant(self.db, CATALOG, True)
        self.assertIsNone(self.progress())


if __name__ == "__main__":
    unittest.main()
