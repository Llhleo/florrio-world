import os
from pathlib import Path
import sqlite3
import struct
import tempfile
import unittest

from grant_owner_fossil import operate


class FossilTests(unittest.TestCase):
    def setUp(self):
        root = tempfile.TemporaryDirectory()
        self.addCleanup(root.cleanup)
        self.db = Path(root.name) / "cf6185d2-preview.sqlite3"
        self.counts = [0] * 1880
        self.counts[10] = 37
        self.counts[1197] = 42
        self.counts[1208] = 78
        self.counts[-1] = 0xffffffff
        with sqlite3.connect(self.db) as c:
            c.executescript("""
                PRAGMA application_id=1128679504; PRAGMA user_version=1;
                CREATE TABLE cf_preview_guest(slot PRIMARY KEY, digest, actor);
                CREATE TABLE cf_preview_name(slot PRIMARY KEY, nickname);
                CREATE TABLE cf_preview_progress(slot PRIMARY KEY, counts);
                INSERT INTO cf_preview_guest VALUES(1,'untouched',x'0102');
                INSERT INTO cf_preview_name VALUES(1,'Fossil_11');
            """)
            c.execute("INSERT INTO cf_preview_progress VALUES(1,?)", (struct.pack("<1880I", *self.counts),))
        os.chmod(self.db, 0o600)

    def read(self):
        with sqlite3.connect(self.db) as c:
            self.assertEqual(c.execute("SELECT digest,actor FROM cf_preview_guest").fetchall(),
                             [("untouched", b"\x01\x02")])
            self.assertEqual(c.execute("SELECT nickname FROM cf_preview_name").fetchall(), [("Fossil_11",)])
            data, = c.execute("SELECT counts FROM cf_preview_progress").fetchone()
        return list(struct.unpack("<1880I", data))

    def test_dry_run_and_repeated_grants_preserve_other_records(self):
        operate(self.db, "Fossil_11", False)
        self.assertEqual(self.read(), self.counts)
        expected = self.counts.copy()
        for idx in range(1190, 1199):
            expected[idx] = max(20, expected[idx])
        for _ in range(2):
            operate(self.db, "Fossil_11", True)
            self.assertEqual(self.read(), expected)

    def test_wrong_owner_and_wrong_store_closed(self):
        with self.assertRaises(ValueError):
            operate(self.db, "Other", True)
        with sqlite3.connect(self.db) as c:
            c.execute("PRAGMA application_id=1")
        with self.assertRaises(ValueError):
            operate(self.db, "Fossil_11", True)
        self.assertEqual(self.read(), self.counts)

    def test_missing_progress_does_not_mint_an_account(self):
        with sqlite3.connect(self.db) as c:
            c.execute("DELETE FROM cf_preview_progress")
        with self.assertRaises(ValueError):
            operate(self.db, "Fossil_11", True)
        with sqlite3.connect(self.db) as c:
            self.assertEqual(c.execute("SELECT count(*) FROM cf_preview_progress").fetchone(), (0,))

    def test_actor_respawn_trigger_is_safe_but_inventory_triggers_are_not(self):
        with sqlite3.connect(self.db) as c:
            c.executescript("""
                CREATE TABLE cf_preview_death(slot PRIMARY KEY, actor);
                INSERT INTO cf_preview_death VALUES(1,x'face');
                CREATE TRIGGER cf_preview_life_committed AFTER UPDATE OF actor ON cf_preview_guest
                BEGIN DELETE FROM cf_preview_death WHERE slot=NEW.slot; END;
            """)
        operate(self.db, "Fossil_11", True)
        expected = self.read()
        self.assertEqual(expected[1190], 20)
        with sqlite3.connect(self.db) as c:
            self.assertEqual(c.execute("SELECT actor FROM cf_preview_death").fetchone(), (b"\xfa\xce",))
            c.execute("CREATE TRIGGER forbidden AFTER UPDATE ON cf_preview_progress "
                      "BEGIN UPDATE cf_preview_guest SET actor=x'0000'; END")
        with self.assertRaises(ValueError):
            operate(self.db, "Fossil_11", True)
        self.assertEqual(self.read(), expected)

    def test_invalid_size_or_overflow_does_not_write(self):
        for bad in (b"\0"*8, struct.pack("<1880I", *([1<<21]+self.counts[1:]))):
            with sqlite3.connect(self.db) as c:
                c.execute("UPDATE cf_preview_progress SET counts=?", (bad,))
            with self.assertRaises(ValueError):
                operate(self.db, "Fossil_11", True)
            with sqlite3.connect(self.db) as c:
                self.assertEqual(c.execute("SELECT counts FROM cf_preview_progress").fetchone(), (bad,))


if __name__ == "__main__":
    unittest.main()
