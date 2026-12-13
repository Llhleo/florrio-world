#!/usr/bin/env python3
"""Safely lift a named, single-owner cf6185d2 preview from Lv1 to Lv200."""
import argparse
import math
from pathlib import Path
import re
import sqlite3
import struct

APP_ID = 1128679504
DB = "cf6185d2-preview.sqlite3"
MAPS = {b"training_grounds", b"garden", b"desert", b"ocean", b"jungle", b"ant_hell", b"hel", b"sewers", b"factory"}


def upgraded(actor: bytes) -> tuple[bytes, int]:
    if not isinstance(actor, bytes) or not 1 <= len(actor) <= 2048 or actor[0] != 1:
        raise ValueError("Unexpected candidate actor")
    map_end = actor.index(0, 1)
    hash_end = actor.index(0, map_end + 1)
    if actor[1:map_end] not in MAPS or not re.fullmatch(b"[0-9a-f]{64}", actor[map_end + 1:hash_end]):
        raise ValueError("Unexpected world identity")
    stats = hash_end + 1
    x, y, hp, cap, mana, cooldown = struct.unpack_from("<6d", actor, stats)
    if not all(math.isfinite(v) for v in (x, y, hp, cap, mana, cooldown)) or not 0 < hp <= cap:
        raise ValueError("Unexpected actor health")
    at = stats + 48
    if actor[at:at + 2] == bytes((200, 1)):
        return actor, 200
    if actor[at:at + 2] != b"\x01\x00" or cap != 200.0 or len(actor) == 2048:
        raise ValueError("Requires a Lv1, no-talent, base-HP actor")
    # Canonical base health is 11634 at and above level 55. Scale
    # existing health rather than making the operation an unrelated heal.
    health = struct.pack("<2d", hp * 11634.0 / cap, 11634.0)
    return actor[:stats + 16] + health + actor[stats + 32:at] + bytes((200, 1)) + actor[at + 1:], 1


def operate(path: Path, nickname: str, apply: bool):
    if not re.fullmatch(r"[A-Za-z0-9_-]{3,13}", nickname):
        raise ValueError("Invalid display ID selector")
    if path.name != DB or path.is_symlink() or not path.is_file():
        raise ValueError("Expected the exact private preview database")
    st = path.stat()
    if st.st_nlink != 1 or st.st_mode & 0o077:
        raise ValueError("Expected a private, unlinked database")
    with sqlite3.connect(path.resolve().as_uri() + "?mode=rw", uri=True) as c:
        c.execute("PRAGMA trusted_schema=OFF")
        c.execute("BEGIN EXCLUSIVE")
        if c.execute("PRAGMA application_id").fetchone() != (APP_ID,) or c.execute("PRAGMA user_version").fetchone() != (1,):
            raise ValueError("Unexpected database identity")
        if c.execute("PRAGMA quick_check").fetchone() != ("ok",):
            raise ValueError("Candidate save sanity check failed")
        records = c.execute("SELECT g.slot,n.nickname,g.actor FROM cf_preview_guest g LEFT JOIN cf_preview_name n USING(slot)").fetchall()
        if len(records) != 1 or records[0][:2] != (1, nickname):
            raise ValueError("Expected exactly the named preview owner")
        actor = records[0][2]
        new, prior = upgraded(actor)
        if apply and new != actor:
            result = c.execute("UPDATE cf_preview_guest SET actor=? WHERE slot=1 AND actor=?", (new, actor))
            if result.rowcount != 1 or c.execute("SELECT actor FROM cf_preview_guest WHERE slot=1").fetchone() != (new,):
                raise ValueError("Candidate actor did not verify")
        print(f"preview_owner=1 prior_level={prior} target_level=200 applied={int(apply)}")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--apply", action="store_true")
    cli.add_argument("--nickname", required=True)
    cli.add_argument("database", type=Path)
    args = cli.parse_args()
    operate(args.database, args.nickname, args.apply)
