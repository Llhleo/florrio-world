#!/usr/bin/env python3
"""Offline, named-owner full talent and Mob Gallery grant for cf6185d2 Dev."""
import argparse
import hashlib
import json
import math
from pathlib import Path
import re
import sqlite3
import struct

from set_owner_test_level import APP_ID, DB, MAPS

TALENTS_SHA = "a11289046356f65755bafa49a1c7751eb5460461ab0579b5da7b3991d9c9ab7e"
TALENTS = Path(__file__).resolve().parents[2] / "reference/2026-12-04/exports/talents.jsonl"


def talent_ids() -> bytes:
    source = TALENTS.read_bytes()
    if hashlib.sha256(source).hexdigest() != TALENTS_SHA:
        raise ValueError("Unexpected preview talent export")
    rows = [json.loads(line) for line in source.splitlines()]
    ids = {row["id"] for row in rows}
    names = {row["sid"] for row in rows}
    if (len(rows) != 96 or len(ids) != 96 or len(names) != 96
        or not all(1 <= i < 112 for i in ids)
        or sum(row["cost"] for row in rows) != 993
        or any(dependency not in names for row in rows for dependency in row.get("deps", ()))):
        raise ValueError("Unexpected preview talent tree")
    return bytes(sorted(ids))


def upgraded(actor: bytes, ids: bytes) -> tuple[bytes, int]:
    if not isinstance(actor, bytes) or not 1 <= len(actor) <= 2048 or actor[0] != 1:
        raise ValueError("Unexpected preview actor")
    at = 1

    def nbytes(size: int) -> bytes:
        nonlocal at
        if at + size > len(actor):
            raise ValueError("Truncated preview actor")
        out = actor[at:at + size]
        at += size
        return out

    def string(limit: int) -> bytes:
        return nbytes(actor.index(0, at, at + limit + 1) - at + 1)[:-1]

    def varuint() -> int:
        value = 0
        for shift in range(0, 29, 7):
            (byte,) = nbytes(1)
            if shift == 28 and byte > 15:
                break
            value |= (byte & 127) << shift
            if byte < 128:
                return value
        raise ValueError("Invalid preview actor integer")

    if string(32) not in MAPS or not re.fullmatch(b"[0-9a-f]{64}", string(64)):
        raise ValueError("Unexpected preview actor map")
    x, y, hp, cap, mana, cooldown = struct.unpack("<6d", nbytes(48))
    if not all(math.isfinite(v) for v in (x, y, hp, cap, mana, cooldown)) or not (
        max(abs(x), abs(y)) <= 1e8 and 0 < hp <= cap <= 1e9
        and 0 <= mana <= 1e9 and 0 <= cooldown <= 1e9
    ):
        raise ValueError("Unexpected preview actor stats")
    if varuint() != 200:
        raise ValueError("Full talents are limited to the named Lv200 preview owner")
    begin = at
    previous = varuint()
    if previous > len(ids):
        raise ValueError("Unexpected previous talent count")
    selected = [varuint() for _ in range(previous)]
    if selected != sorted(set(selected)) or any(i not in ids for i in selected):
        raise ValueError("Unexpected previous talent selection")
    end = at
    for _ in range(20):
        kind = varuint()
        if kind and (kind > 119 or nbytes(1)[0] > (8 if kind == 119 else 9)):
            raise ValueError("Unexpected preview actor gear")
    (has_checkpoint,) = nbytes(1)
    if has_checkpoint == 1:
        if string(32) not in MAPS or not string(256) or varuint() > 256:
            raise ValueError("Unexpected preview actor checkpoint")
        nbytes(16)
        if nbytes(1)[0] > 1:
            raise ValueError("Unexpected preview actor checkpoint flag")
    if has_checkpoint > 1 or at != len(actor):
        raise ValueError("Unexpected preview actor tail")
    result = actor[:begin] + bytes((len(ids),)) + ids + actor[end:]
    if len(result) > 2048:
        raise ValueError("Expanded preview actor exceeds its schema")
    return result, previous


def operate(path: Path, nickname: str, apply: bool) -> dict:
    if not re.fullmatch(r"[A-Za-z0-9_-]{3,13}", nickname):
        raise ValueError("Invalid expected display ID")
    if path.name != DB or path.is_symlink() or not path.is_file() or path.parent.is_symlink():
        raise ValueError("Expected the exact private preview database")
    st = path.stat()
    if st.st_nlink != 1 or st.st_mode & 0o077 or path.parent.stat().st_mode & 0o077:
        raise ValueError("Expected a private, unlinked preview save and directory")
    with path.open("rb") as handle:
        header = handle.read(100)
    if len(header) != 100 or header[:16] != b"SQLite format 3\0" or header[18:20] != b"\1\1" or (
        int.from_bytes(header[60:64], "big"), int.from_bytes(header[68:72], "big")
    ) != (1, APP_ID):
        raise ValueError("Unexpected preview database identity")
    ids = talent_ids()
    mode = "rw" if apply else "ro"
    with sqlite3.connect(path.resolve().as_uri() + "?mode=" + mode, uri=True, timeout=1) as db:
        db.execute("PRAGMA trusted_schema=OFF")
        db.execute("BEGIN EXCLUSIVE" if apply else "BEGIN")
        if db.execute("PRAGMA quick_check").fetchone() != ("ok",):
            raise ValueError("Preview save integrity check failed")
        rows = db.execute("SELECT g.slot,g.digest,n.nickname,g.actor FROM cf_preview_guest g "
                          "JOIN cf_preview_name n USING(slot)").fetchall()
        if len(rows) != 1 or rows[0][0] != 1 or rows[0][2] != nickname:
            raise ValueError("Expected exactly the named preview owner")
        _, digest, _, actor = rows[0]
        if not isinstance(digest, str) or not re.fullmatch("[0-9a-f]{64}", digest):
            raise ValueError("Unexpected preview owner binding")
        next_actor, previous = upgraded(actor, ids)
        if apply:
            db.execute("CREATE TABLE IF NOT EXISTS cf_preview_owner_unlock("
                       "slot INTEGER PRIMARY KEY CHECK(slot=1) REFERENCES cf_preview_guest(slot),"
                       "digest TEXT NOT NULL CHECK(typeof(digest)='text' AND length(digest)=64))")
            if next_actor != actor and db.execute(
                "UPDATE cf_preview_guest SET actor=? WHERE slot=1 AND digest=? AND actor=?",
                (next_actor, digest, actor),
            ).rowcount != 1:
                raise ValueError("Preview actor changed during grant")
            db.execute("INSERT INTO cf_preview_owner_unlock(slot,digest) VALUES(1,?) "
                       "ON CONFLICT(slot) DO UPDATE SET digest=excluded.digest", (digest,))
            row = db.execute("SELECT g.actor,u.digest FROM cf_preview_guest g "
                             "JOIN cf_preview_owner_unlock u USING(slot) WHERE g.slot=1").fetchone()
            if row != (next_actor, digest):
                raise ValueError("Preview owner grant did not verify")
        return {"owner_slot": 1, "level": 200, "previous_talents": previous,
                "talents": len(ids), "budget": 993, "applied": apply}


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--apply", action="store_true", help="requires stopped Dev service and backup")
    cli.add_argument("--nickname", required=True)
    cli.add_argument("database", type=Path)
    opts = cli.parse_args()
    try:
        print(json.dumps(operate(opts.database, opts.nickname, opts.apply)))
    except (OSError, ValueError, sqlite3.Error) as error:
        cli.exit(1, f"Preview grant aborted: {error}\n")
