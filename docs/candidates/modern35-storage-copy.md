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
eligibility, drop delivery, crafting nor new presentation are turned on.

The focused native test covers source-byte preservation, accounted historical
profiles and settings, fresh and earliest supported v1 profiles, two reopens,
the added fields, bound checks and rollback on an injected transactional
failure. Any release must still validate the actual client contract and use a
separate process and store. Never run this trial against a live, changing save
directory: the isolation contract requires a stable test input and a distinct
output directory.
