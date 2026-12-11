#!/usr/bin/env python3
"""Preview or grant minimum supported item stacks and level to one local public player ID.

Defaults to a dry run. Use --apply to commit. No account tokens are accepted or
printed. This tool changes the database, not the world: reconnect the target
player for immediate application of any level-dependent physics.
"""
import argparse
import json
from pathlib import Path
import re
import sqlite3

ROOT = Path(__file__).resolve().parents[2]
MAX_SQL_INT = 2**63 - 1


def grant(args):
    if not 1 <= args.player <= MAX_SQL_INT:
        raise ValueError("expected a positive public player ID")
    if not 1 <= args.count <= 2**32 - 1 or not 0 <= args.rarity_min <= args.rarity_max <= 9:
        raise ValueError("count/rarities outside the reconstruction's supported ranges")
    catalog = json.loads((ROOT / "data/catalog/catalog.json").read_text())["petals"]
    ids = {item["id"] for item in catalog}
    if args.types:
        selected = set()
        for text in args.types.split(","):
            low, sep, high = text.partition("-")
            a, b = int(low), int(high if sep else low)
            if not 1 <= a <= b <= max(ids):
                raise ValueError("invalid petal ID selection")
            selected.update(range(a, b + 1))
        if not selected <= ids:
            raise ValueError("petal ID not found in the local catalog")
    else:
        selected = ids
    if args.skip_petals and args.level is None:
        raise ValueError("nothing selected; provide --level when skipping petals")
    rows = [(item["id"], rarity["rarity"]) for item in catalog if item["id"] in selected
            for rarity in item["rarities"] if rarity["status"] == "exported"
            and args.rarity_min <= rarity["rarity"] <= args.rarity_max]
    if not args.skip_petals and not rows:
        raise ValueError("no supported catalog entries in this type/rarity selection")
    xp = None
    if args.level is not None:
        header = (ROOT / "server/core/level_stats.hpp").read_text()
        section = re.search(r"level_experience_thresholds\{\{(.*?)\}\};", header, re.S)
        thresholds = list(map(int, re.findall(r"(\d+)\s*LL", section[1]))) if section else []
        if not 1 <= args.level <= len(thresholds):
            raise ValueError("level outside the local client's generated level curve")
        xp = thresholds[args.level - 1]
    if not args.db.is_file():
        raise ValueError("guest database not found")
    with sqlite3.connect(args.db.resolve().as_uri() + ("?mode=rw" if args.apply else "?mode=ro"),
                         uri=True, timeout=10) as db:
        db.execute("PRAGMA foreign_keys=ON")
        db.execute("BEGIN IMMEDIATE" if args.apply else "BEGIN")
        record = db.execute("SELECT p.account,p.version,p.experience FROM guests g "
                            "JOIN profiles p ON p.account=g.token WHERE g.rowid=?",
                            (args.player,)).fetchone()
        if not record:
            raise ValueError("no initialized player with that public ID")
        account, version, old_xp = record
        new_xp = max(old_xp, xp if xp is not None else old_xp)
        existing = {(type_, rarity): count for type_, rarity, count in db.execute(
            "SELECT type,rarity,count FROM inventory WHERE account=?", (account,))}
        pending = [] if args.skip_petals else [(a, b) for a, b in rows if existing.get((a,b), 0) < args.count]
        changed = bool(pending or old_xp != new_xp)
        if changed and version == MAX_SQL_INT:
            raise ValueError("profile version exhausted")
        if args.apply and changed:
            db.executemany("INSERT INTO inventory(account,type,rarity,count) VALUES(?,?,?,?) "
                           "ON CONFLICT(account,type,rarity) DO UPDATE SET count=excluded.count",
                           ((account, a, b, args.count) for a, b in pending))
            db.execute("UPDATE profiles SET experience=?,version=version+1 WHERE account=?",
                       (new_xp, account))
        return {"playerId":args.player, "rowsToRaise":len(pending), "xpBefore":old_xp,
                "xpAfter":new_xp, "applied":bool(args.apply and changed)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("player", type=int, help="public numeric ID from the admin panel")
    parser.add_argument("--db", required=True, type=Path)
    parser.add_argument("--types", help="catalog IDs or ranges; e.g. 1,5-10")
    parser.add_argument("--level", type=int, help="minimum level, default no XP change")
    parser.add_argument("--count", type=int, default=999, help="minimum stack size")
    parser.add_argument("--rarity-min", type=int, default=1)
    parser.add_argument("--rarity-max", type=int, default=8)
    parser.add_argument("--skip-petals", action="store_true")
    parser.add_argument("--apply", action="store_true", help="save the grant in the database")
    try:
        result = grant(parser.parse_args())
    except (ValueError, OSError, sqlite3.Error) as error:
        parser.exit(2, f"grant: {error}\n")
    print(json.dumps(result, sort_keys=True))


if __name__ == "__main__":
    main()
