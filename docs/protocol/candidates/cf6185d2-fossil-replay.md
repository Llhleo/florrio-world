# cf6185d2 Fossil: isolated obtain and equipment conformance

**Scope.** This page describes the original synthetic pickup fixture, not the
newer candidate gateway. For the actual owner grant, authoritative equip and
restart checks, see [the staged gateway](cf6185d2-fossil-owner.md).

**What this proves.** The exact pinned original client can consume item ID
119 as a world collectible, accept the resulting authoritative inventory
count, send the inventory-to-slot request from a real mouse drag, and read
the server's corresponding active slot update. ID 119 starts at **zero**.
This is not a synthetic pre-filled inventory test.

The test drives the existing Garden and its actual pickup transaction seam.
After genuine native movement enters the scene, the fixture deliberately
places one tagged, common test collectible. The current WorldInstance uses
a legacy Basic identity internally for that test ticket; only the candidate
rendering and inventory transport represent it as Fossil. The actual world
enforces arrival delay, proximity, removal only after commit and failed
commit retry. The first callback deliberately fails; the item stays and stock
remains zero. The second calls existing SQLite Guests::pickup in an in-memory
database, and a duplicate of the same key leaves the count at one. Only that
committed absolute quantity reaches the next native profile. Neither a live
player token nor any persistent save enters the fixture.

The native browser needs one disposable tutorial-complete preference, opens
Inventory with its real hotkey, and drags the actually rendered Fossil tile
into primary slot 0. The build's reliable command is 36 (the legacy bound
build uses 32). After slot, petal varuint and nonempty rarity, its payload is
00 77 00 for slot 0 / Fossil 119 / Common. The pending movement records may
precede it in the same batch; the proof parses only a complete known batch
after the pickup receipt. Equipment projection uses sparse entity field 14:
one-based slot delta XOR 1, petal ID and rarity, then nested and entity
terminators. The fixture-only slot is set only with verified ownership.
Gameplay socket parsing remains opt-out, so it never falsely acknowledges an
equipment mutation it cannot commit.

**What remains blocked.** This proof deliberately supplies a test drop, not
a production Tomb loot roll. Tomb's catalog association is known, but the
real loot requirement, rarity distribution and rates are unverified. The
test does not materialize a real Fossil combat body or validate size,
collision, ability, real recharge beyond this evidence, crafting, saved
loadout, persistence after restart, or natural acquisition. No legacy
registry, catalog, SQL migration or deployment is changed. The old
WorldCatalog remains 118 items; stock rows can physically store 119 but the
active equipment path rejects it and legacy inventory and loadout frames
cannot encode it. The isolated probe is not an activation criterion.

## Run

Build the conformance CLI and bootstrap observer in the usual CMake test
configuration. Point the asset and browser variables at the approved local
copies; originals are neither stored nor fetched by the test.

    build=build/world/native
    cmake --build "$build" --target world_cf6185d2_bootstrap_fixture world_cf6185d2_fossil_replay
    ctest --test-dir "$build" -R '^world_cf6185d2_fossil_replay$' --output-on-failure
    export WORLD_CANDIDATE_BOOTSTRAP_BINARY="$PWD/$build/world_cf6185d2_bootstrap_fixture"
    export WORLD_CANDIDATE_FOSSIL_BINARY="$PWD/$build/world_cf6185d2_fossil_replay"
    export WORLD_CANDIDATE_ASSETS=/path/to/cf6185d2 WORLD_BROWSER=/path/to/chromium
    node --test tests/candidate/fossil-replay.browser.test.mjs

The browser case explicitly skips if a required variable is missing. CTest
independently exercises invalid/truncated descriptors, the unowned reject
and forced-drop transaction. Even a passing browser result does not grant
permission to deploy or migrate a real inventory.
