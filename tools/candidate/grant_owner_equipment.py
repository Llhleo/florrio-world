#!/usr/bin/env python3
"""Offline inventory top-up for an existing cf6185d2 single-guest preview."""
import argparse
import json
from pathlib import Path
import sqlite3
import struct

APP_ID = 1128679504
INVENTORY = 1200
COUNTER_COUNT = 1880
FORMAT = f"<{COUNTER_COUNT}I"
COPIES = 20


def grant(db_path: Path, catalog_path: Path, apply: bool):
    catalog = json.loads(catalog_path.read_text())
    assert len(catalog["petals"]) == 118
    allowed = set()
    for petal in catalog["petals"]:
        pid = petal["id"]
        assert 1 <= pid <= 118 and len(petal["rarities"]) == 10
        for rarity in petal["rarities"]:
            rank = rarity["rarity"]
            assert 0 <= rank <= 9 and rarity["status"] in ("empty", "exported")
            if rarity["status"] == "exported":
                allowed.add(pid * 10 + rank)
    assert len(allowed) == 1030
    assert db_path.name == "cf6185d2-preview.sqlite3"
    assert db_path.is_file() and not db_path.is_symlink()
    assert db_path.stat().st_nlink == 1 and db_path.stat().st_mode & 0o077 == 0
    with sqlite3.connect(db_path.resolve().as_uri() + "?mode=rw", uri=True) as connection:
        connection.execute("PRAGMA trusted_schema=OFF")
        connection.execute("BEGIN EXCLUSIVE")
        assert connection.execute("PRAGMA application_id").fetchone() == (APP_ID,)
        assert connection.execute("PRAGMA user_version").fetchone() == (1,)
        assert connection.execute("PRAGMA quick_check").fetchone() == ("ok",)
        owners = connection.execute("SELECT slot, length(actor) FROM cf_preview_guest").fetchall()
        assert len(owners) == 1 and owners[0][0] == 1 and (owners[0][1] or 0) > 0, "No existing player with a saved character"
        row = connection.execute("SELECT counts FROM cf_preview_progress WHERE slot=1").fetchone()
        # Migration from a missing progress row starts empty. At most 20
        # equipment slots can hold a variant, and every valid variant gets 20.
        counts = list(struct.unpack(FORMAT, row[0])) if row else [0] * COUNTER_COUNT
        assert all(n < (1 << 21) for n in counts[:INVENTORY])
        updated = counts.copy()
        for i in allowed:
            updated[i] = max(COPIES, counts[i])
        difference = sum(a != b for a, b in zip(counts, updated))
        if apply and difference:
            assert connection.execute(
                "INSERT INTO cf_preview_progress(slot,counts) VALUES(1,?) "
                "ON CONFLICT(slot) DO UPDATE SET counts=excluded.counts",
                (struct.pack(FORMAT, *updated),),
            ).rowcount == 1
            result = struct.unpack(FORMAT, connection.execute(
                "SELECT counts FROM cf_preview_progress WHERE slot=1"
            ).fetchone()[0])
            assert all(result[i] >= COPIES for i in allowed)
            assert all(result[i] == counts[i] for i in range(COUNTER_COUNT) if i not in allowed)
        print(f"owner=1 supported={len(allowed)} topped_up={difference} min_copies={COPIES} applied={int(apply)}")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--apply", action="store_true")
    cli.add_argument("database", type=Path)
    cli.add_argument("catalog", type=Path)
    args = cli.parse_args()
    grant(args.database, args.catalog, args.apply)
