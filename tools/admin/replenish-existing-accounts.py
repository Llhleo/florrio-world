#!/usr/bin/env python3
"""Restore the existing private-server roster from its checked-in catalogs."""
import argparse
import json
import os
from pathlib import Path
import sqlite3


ROOT = Path(__file__).resolve().parents[2]
LEVEL_200_XP = 43_191_237_795_805
TP_AT_LEVEL_200 = 399
COPIES = 20
SLOT_TALENTS = (7, 8, 9, 10, 11)


def catalog():
    content = json.loads((ROOT / 'data/catalog/catalog.json').read_text())
    items = [(petal['id'], tier['rarity']) for petal in content['petals']
             for tier in petal['rarities'] if tier['status'] == 'exported']
    client = ROOT / 'reference' / '2026-12-04'
    nodes = [json.loads(line) for line in (client / 'exports/talents.jsonl').read_text().splitlines()]
    ids = {node['sid']: node['id'] for node in nodes}
    talents = {node['id']: (node['cost'], {ids[parent] for parent in node.get('deps', [])})
               for node in nodes}
    if len(set(items)) != 1030 or len(talents) != 96:
        raise ValueError('Unexpected client catalogs; review before updating player data')
    return items, talents


def repair_talents(original, definitions):
    if not original <= definitions.keys():
        raise ValueError('Unexpected talent ID in player data')
    if (sum(definitions[node][0] for node in original) <= TP_AT_LEVEL_200 and
            all(definitions[node][1] <= original for node in original)):
        return original

    # Keep the original slot unlocks first. Other selections retain their
    # prerequisites, with 15 free points for accounts repaired from over budget.
    selected = set()
    budget = TP_AT_LEVEL_200 - 15
    order = (*SLOT_TALENTS, *(node for node in sorted(original) if node not in SLOT_TALENTS))
    for node in order:
        if node not in original:
            continue
        cost, parents = definitions[node]
        if cost <= budget and parents <= selected:
            selected.add(node)
            budget -= cost
    return selected


def update(db, items, definitions):
    db.execute('BEGIN IMMEDIATE')
    roster = db.execute('SELECT g.rowid,p.account,p.experience FROM profiles p '
                        'JOIN guests g ON g.token=p.account ORDER BY g.rowid').fetchall()
    changes = []
    for number, account, experience in roster:
        owned = dict(((kind, tier), count) for kind, tier, count in db.execute(
            'SELECT type,rarity,count FROM inventory WHERE account=?', (account,)))
        pending = [(account, kind, tier, COPIES) for kind, tier in items
                   if owned.get((kind, tier), 0) < COPIES]
        before = {row[0] for row in db.execute('SELECT id FROM talents WHERE account=?', (account,))}
        after = repair_talents(before, definitions)
        # Slot talents are a linear chain. Abort if an inconsistent legacy
        # account needs slot layout changes that require a separate repair.
        if (before - after).intersection(SLOT_TALENTS):
            raise ValueError(f'Player {number} has inconsistent slot prerequisites')
        db.executemany('INSERT INTO inventory(account,type,rarity,count) VALUES(?,?,?,?) '
                       'ON CONFLICT(account,type,rarity) DO UPDATE SET count=excluded.count', pending)
        db.executemany('DELETE FROM talents WHERE account=? AND id=?',
                       [(account, node) for node in sorted(before - after)])
        if pending or before != after or experience < LEVEL_200_XP:
            db.execute('UPDATE profiles SET experience=max(experience,?),version=version+1 '
                       'WHERE account=?', (LEVEL_200_XP, account))
        assert db.execute('SELECT count(*) FROM inventory WHERE account=? AND count>=?',
                          (account, COPIES)).fetchone()[0] >= len(items)
        changes.append({'player': number, 'petal_variants': len(items), 'topped_up': len(pending),
                        'talents_retained': len(after),
                        'available_tp': TP_AT_LEVEL_200 - sum(definitions[node][0] for node in after)})
    if db.execute('PRAGMA quick_check').fetchone() != ('ok',):
        raise ValueError('SQLite verification failed')
    return changes


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('database', type=Path)
    parser.add_argument('--backup', type=Path, required=True)
    args = parser.parse_args()
    items, definitions = catalog()
    args.database = args.database.resolve(strict=True)
    os.umask(0o077)
    with sqlite3.connect(f'{args.database.as_uri()}?mode=rw', uri=True, timeout=5) as db:
        with args.backup.open('xb'):
            pass
        with sqlite3.connect(args.backup) as snapshot:
            db.backup(snapshot)
            if snapshot.execute('PRAGMA quick_check').fetchone() != ('ok',):
                raise ValueError('SQLite backup verification failed')
        changes = update(db, items, definitions)
    print(json.dumps({'backup': str(args.backup), 'accounts': changes}, ensure_ascii=False))


if __name__ == '__main__':
    main()
