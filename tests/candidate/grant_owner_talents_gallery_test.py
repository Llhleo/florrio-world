"""Offline grant mutation and rejection using disposable candidate databases."""
import hashlib
from pathlib import Path
import sqlite3
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tools/candidate'))
import grant_owner_talents_gallery as grant


def actor(level: int = 200) -> tuple[bytes, int, bytes]:
    head = (b'\1desert\0' + b'c' * 64 + b'\0' + struct.pack('<6d', 55, 59, 5000, 15124, .5, 3)
            + (b'\xc8\1' if level == 200 else bytes((level,))))
    tail = bytes([119, 0] + [0] * 19 + [1]) + b'desert\0gate-2\0' + bytes([4]) + struct.pack('<QQB', 42, 4, 1)
    return head + bytes((2, 12, 52)) + tail, len(head), tail


class GrantTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.db = Path(self.tmp.name) / grant.DB
        self.digest = hashlib.sha256(b'test-fixture').hexdigest()
        self.actor, self.head, self.tail = actor()
        with sqlite3.connect(self.db) as c:
            c.executescript(f'PRAGMA application_id={grant.APP_ID}; PRAGMA user_version=1;'
                            'CREATE TABLE cf_preview_guest(slot INTEGER PRIMARY KEY,digest TEXT,actor BLOB);'
                            'CREATE TABLE cf_preview_name(slot INTEGER PRIMARY KEY,nickname TEXT);'
                            'CREATE TABLE cf_preview_progress(slot INTEGER PRIMARY KEY,counts BLOB);'
                            "INSERT INTO cf_preview_name VALUES(1,'Test-Owner');")
            c.execute('INSERT INTO cf_preview_guest VALUES(1,?,?)', (self.digest, self.actor))
            c.execute('INSERT INTO cf_preview_progress VALUES(1,?)', (bytes(range(235))*32,))
        self.db.chmod(0o600)

    def test_readonly_and_atomic_change_exactly_the_actor_talents(self):
        original = self.db.read_bytes()
        summary = grant.operate(self.db, 'Test-Owner', False)
        self.assertEqual((summary['previous_talents'], summary['talents'], summary['budget']), (2, 96, 993))
        self.assertEqual(self.db.read_bytes(), original)
        grant.operate(self.db, 'Test-Owner', True)
        with sqlite3.connect(self.db) as c:
            saved = c.execute('SELECT actor FROM cf_preview_guest WHERE slot=1').fetchone()[0]
            self.assertEqual(saved, self.actor[:self.head] + bytes((96,)) + grant.talent_ids() + self.tail)
            self.assertEqual(c.execute('SELECT * FROM cf_preview_owner_unlock').fetchall(), [(1, self.digest)])
            self.assertEqual(c.execute('SELECT * FROM cf_preview_name').fetchall(), [(1, 'Test-Owner')])
            self.assertEqual(c.execute('SELECT * FROM cf_preview_progress').fetchall(), [(1, bytes(range(235))*32)])
        again = grant.operate(self.db, 'Test-Owner', True)
        self.assertEqual(again['previous_talents'], 96)

    def test_wrong_owner_or_wrong_level_is_nonmutating(self):
        original = self.db.read_bytes()
        with self.assertRaisesRegex(ValueError, 'named preview owner'):
            grant.operate(self.db, 'Other-Owner', True)
        self.assertEqual(self.db.read_bytes(), original)
        with sqlite3.connect(self.db) as c:
            c.execute('UPDATE cf_preview_guest SET actor=?', (actor(1)[0],))
        original = self.db.read_bytes()
        with self.assertRaisesRegex(ValueError, 'Lv200'):
            grant.operate(self.db, 'Test-Owner', True)
        self.assertEqual(self.db.read_bytes(), original)

    def test_active_preview_and_unmarked_schema_are_rejected(self):
        original = self.db.read_bytes()
        with sqlite3.connect(self.db) as c:
            c.execute('BEGIN EXCLUSIVE')
            with self.assertRaisesRegex(sqlite3.OperationalError, 'locked'):
                grant.operate(self.db, 'Test-Owner', True)
        self.assertEqual(self.db.read_bytes(), original)
        with sqlite3.connect(self.db) as c:
            c.execute('PRAGMA application_id=13')
        original = self.db.read_bytes()
        with self.assertRaisesRegex(ValueError, 'identity'):
            grant.operate(self.db, 'Test-Owner', True)
        self.assertEqual(self.db.read_bytes(), original)


if __name__ == '__main__':
    unittest.main()
