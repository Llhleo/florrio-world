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
