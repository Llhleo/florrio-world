# Isolated progress storage trial

The existing CF private-server format remains the default. This optional
candidate helper prepares a separate SQLite copy; it does not rewrite the
source, change the native gateway, or deploy anything. The old loader rejects
the new format even if a file is renamed.

The trial keeps the old 7,520-byte record for inspection and adds an explicit
7,624-byte local progress record, with room for Crystal Shard item #120 at
ranks 0–8 and Scarab #85 / Golden Scarab #86 at **legacy-style local Gallery
indices 0–7**. The Gallery size is not a finding about the current official
format or supported Eternal progression; rank index 8 and any additional
ranks need separate validation before integration. Neither unlocks, spawn
eligibility, live drop delivery, crafting nor new presentation are turned on.

The focused native test covers source-byte preservation, accounted historical
profiles and settings, fresh and earliest supported v1 profiles, two reopens,
the added fields, bound checks and rollback on an injected transactional
failure. Any release must still validate the actual client contract and use a
separate process and store. Never run this trial against a live, changing save
directory: the isolation contract requires a stable test input and a distinct
output directory.


## Copied-profile Crystal pickup rehearsal

The offline Store accepts an encounter ID for a synthetic credited defeat:
`record_scarab_defeat(id, species, galleryRank)` increments the matching
Gallery cell, **not inventory**. A scenario that explicitly selects an eligible
Crystal drop calls `stage_crystal_drop(id, shardRank)`; no kill-to-drop
probability or rank-selection algorithm is assumed. `collect_crystal_drop(id)`
then credits the pinned catalog count to the selected rank: one for #85, ten
for #86. This is a **local candidate settlement rule**, not evidence that
official servers award a stack rather than independently rolling items.
No guest/client packet can call these methods. They do not spawn a mob, offer
a world pickup, or alter release activation.

The copied SQLite file records progress and the encounter receipt in the same
transaction. Exact repeats return false (no change), including after reopen;
conflicting IDs/ranks or invalid transitions are refused. A full inventory
refuses the **entire** stack without consuming it. Each copied account has its
own journal limited to 4,096 encounters; a full journal refuses new ones and
never evicts records that guard against replay. The additive trial table
requires SQLite 3.37+ and is not created by a legacy/candidate gateway.
The native test also injects failure between inventory and receipt writes,
retries concurrently through two connections, reopens both formats, and checks
isolation between two copies. Remaining gates: assign encounters from an
authoritative in-world event, validate claimant eligibility, official rolls and
true stock-client pickup/relog/Gallery display before any activation.

### Selected-world-card boundary

The optional copied-store API also accepts a server-selected card with its
durable world drop key, observed item ID, rank and quantity. The explicit
staging call binds one key to one credited trial encounter in the same SQLite
transaction. The subsequent pickup must match key, **item #120**, rank and
quantity exactly, including after a restart. The world key cannot be reused
for another encounter in that copied save. Unkeyed rehearsal calls cannot
claim a world-bound card. A replay of the exact completed operation means it
was already settled; rejection or I/O failure must leave the card in-world.

This covers distinct observed quantities of 1 and 10 only. A changed count
(e.g. 11 after merging) is rejected rather than interpreted as one of them.
The native test drives real Rock death and proximity pickup in Garden, and
shows that the resulting valid legacy drop key cannot become Crystal credit.
Successful #120 cases still use explicit synthetic card evidence; the
unchanged game catalog and live gameplay projection cannot produce these
new IDs. A future matched-build authority must supply the stable encounter-to-
drop relationship **before any merge**, genuine claimant ownership and its
actual roll/rank outcome. The currently independent defeat and drop keys
alone do not establish that relationship. No gateway or deployment uses this
helper.
