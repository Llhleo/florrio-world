#!/usr/bin/env python3
"""Offline cf6185d2 owner top-up. Stop the preview and back up its database first."""
import argparse
from contextlib import closing
from pathlib import Path
import re
import sqlite3
import struct

COUNTS = struct.Struct("<1880I")
FOSSIL = range(1190, 1199)  # Common through Eternal only. 1199 is NOT exported.
COPIES = 20


def operate(path: Path, nickname: str, apply: bool):
    if not re.fullmatch(r"[A-Za-z0-9_-]{3,13}", nickname):
        raise ValueError("Invalid preview nickname")
    if path.name != "cf6185d2-preview.sqlite3" or path.is_symlink() or not path.is_file():
        raise ValueError("Expected the exact private preview database")
    st = path.stat()
    if st.st_nlink != 1 or st.st_mode & 0o077:
        raise ValueError("Expected a private, unlinked database")
    mode = "rw" if apply else "ro"
    uri = path.resolve().as_uri() + "?mode=" + mode
    with closing(sqlite3.connect(uri, uri=True, timeout=1)) as db, db:
        db.execute("PRAGMA trusted_schema=OFF")
        db.execute("BEGIN EXCLUSIVE" if apply else "BEGIN")
        if db.execute("PRAGMA application_id").fetchone() != (1128679504,) or \
                db.execute("PRAGMA user_version").fetchone() != (1,):
            raise ValueError("Unexpected database identity")
        # The respawn schema has a trigger on actor writes. Only this
        # single progress row is updated, never the guest or death rows.
        if db.execute("PRAGMA quick_check").fetchall() != [("ok",)] or \
                db.execute("SELECT 1 FROM sqlite_schema WHERE type='trigger' "
                           "AND lower(tbl_name)='cf_preview_progress'").fetchone():
            raise ValueError("Unexpected database integrity or trigger")
        owners = db.execute(
            "SELECT g.slot,n.nickname,typeof(g.actor),length(g.actor) "
            "FROM cf_preview_guest g LEFT JOIN cf_preview_name n USING(slot)"
        ).fetchall()
        if len(owners) != 1 or owners[0][:3] != (1, nickname, "blob") or not 1 <= owners[0][3] <= 2048:
            raise ValueError("Expected exactly the named saved preview owner")
        rows = db.execute("SELECT slot, counts FROM cf_preview_progress").fetchall()
        if len(rows) != 1 or rows[0][0] != 1 or not isinstance(rows[0][1], bytes) or len(rows[0][1]) != COUNTS.size:
            raise ValueError("Expected one existing v12 preview progress record")
        before = rows[0][1]
        counts = list(COUNTS.unpack(before))
        if any(v >= 1 << 21 for v in counts[:1200]):
            raise ValueError("Invalid inventory count")
        changed = sum(counts[i] < COPIES for i in FOSSIL)
        for index in FOSSIL:
            counts[index] = max(counts[index], COPIES)
        if apply and changed:
            after = COUNTS.pack(*counts)
            if after[:1190*4] != before[:1190*4] or after[1199*4:] != before[1199*4:]:
                raise ValueError("Unexpected non-Fossil data change")
            result = db.execute("UPDATE cf_preview_progress SET counts=? WHERE slot=1 AND counts=?", (after, before))
            if result.rowcount != 1 or db.execute("SELECT counts FROM cf_preview_progress").fetchall() != [(after,)]:
                raise ValueError("Fossil ownership did not verify")
    print(f"owner=1 petal=119 variants=9 topped_up={changed} min_copies={COPIES} applied={int(apply)}")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--apply", action="store_true")
    cli.add_argument("--nickname", required=True)
    cli.add_argument("database", type=Path)
    args = cli.parse_args()
    operate(args.database, args.nickname, args.apply)
