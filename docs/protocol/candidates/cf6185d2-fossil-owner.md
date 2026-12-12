# Fossil (119) in the staged cf6185d2 preview

The historical pickup replay used a tagged Basic. The opt-in gateway now
registers a distinct Fossil in memory **after** verifying the staged catalog
digest. Its loader, not the legacy 118-item registry, accepts ID 119 and
ranks 0 through 8. The normal inventory ownership check applies to all 20
slots. The same typed item reaches simulation, equipment, world snapshots,
SQLite actor records and reconnects.

The supplied snapshot cf6185d2dc13ee53eb001bc77cf608c2106c6e61 had these
evidence hashes:

- fossil.json: 1a3c2bfa81e7c59c8ee1cae455a60dd6699cb0af91e2fd945a5c9143e4b228e8
- catalog-types.csv: 3fa6f18db13b5a1f91f24bfbac35796479f0deaef2a3952d4e677bc4e8256688

Common: 102 HP, 3.2 armor, 5 damage, 10 s reload. Each successive exported
tier triples health and damage; armor follows the recorded display values.
All nine tiers are Normal attack and Normal body. The client confirms the
item and displayed attributes, **not** the official server's hidden armor
calculation, collision radius or drop mechanics. This preview uses its
existing armored contact behavior and normal contact radius. It adds no
Tomb loot, crafting, shop offer, Unique tier, or entitlement for other users.

## Offline owner action

Use only with the approved, stopped single-owner preview and an independent,
integrity-checked pre-change backup. Keep the backup outside the save directory.
An already populated v12 progress record and an exact nickname match are
required. Nothing is written on the first invocation.

    python3 tools/candidate/grant_owner_fossil.py "$DB" --nickname "$OWNER"
    python3 tools/candidate/grant_owner_fossil.py "$DB" --nickname "$OWNER" --apply
    python3 tools/candidate/grant_owner_fossil.py "$DB" --nickname "$OWNER"

The third command must show topped_up=0. Each tier is raised to at least 20,
not incremented by 20. No other inventory bytes, Gallery counts, actor slots,
current equipment or account identity are altered. Never launch a pre-Fossil
binary against an actor wearing 119: on emergency rollback restore the matching
pre-change save and binary together. Preserve a copy of newer progress first.

## Regression

Build the optional local gateway and world_cf6185d2_mechanics_test. Set
WORLD_CANDIDATE_GATEWAY_BINARY and WORLD_CANDIDATE_MECHANICS_BINARY to
those executables, WORLD_CANDIDATE_ASSETS to the approved local files, and
WORLD_BROWSER to Chromium. The browser case skips without these local inputs.

    PYTHONPATH=tools/candidate python3 tests/candidate/test_grant_owner_fossil.py
    node --test tests/candidate/runtime-catalog.test.mjs tests/candidate/fossil-owner.browser.test.mjs

The browser uses a disposable Lv200 owner with all 1030 legacy variants,
searches for Fossil, drags Eternal over an occupied Basic, restarts the
gateway and verifies the same slot and inventory in Simplified Chinese.
Equipping one leaves 19 available while the owner retains all 20 copies.
