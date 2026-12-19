# Stock Scarab and Crystal: isolated authoritative encounter

The pinned 35adb4f public client catalog is the basis for the Common normal
and golden Scarab display rows: both have 20 Armored HP, 10 Normal contact
damage and 1 armor. The selected Crystal Shard stack sizes are 1 for #85
and 10 for #86; item ID is 120. The stock browser catalog test verifies those
rows. Do not interpret its baseChance field as total kill probability.

`world_m28_scarab_world_test` registers those three identities only in an
in-memory catalog owned by its disposable WorldInstance. The regular catalog,
legacy registry, old profile projection and wire encoders continue to reject
the new identities. The stationary fixture and its hitbox size only keep the
test encounter reproducible; they are not an implementation of official AI
or an official radius observation. No network endpoint accepts trial actions.

The first real Basic contact applies 9 damage after armor, and WorldInstance
records Normal versus Armored. Subsequent real movement follows knockback
until combat settles a defeat. The authority's generated defeat event counts
towards the killer's Gallery. The harness then explicitly chooses to place a
real item at the death event's position on the first two defeats (1 and 10);
a third defeat increments the Gallery without producing a drop. Those choices
test both selected and unselected loot without choosing a probability or
a rarity policy. The event ordinal in the disposable harness is bound to the
engine-generated defeat key; it is not yet a production encounter allocator.

A nearby non-owner cannot collect either personal drop. The owner triggers
ordinary proximity pickup through WorldInstance. A SQLite trigger forces the
first transaction to abort after the attempted inventory update. The world
retains the same item and its generated key, then retries and removes it only
after a durable commit. The owner's copied Save has 11 crystals and records
both species in the Gallery; the other copied Save remains unchanged, existing
CF inventory survives, and reopened receipt replay grants nothing. The CF
projector is expressly tested against mobs #85/#86 and item #120; it never sends
them to that client. No live account, server or production file is read.

```sh
cmake --build build/world/native --target world_m28_scarab_world_test world_m28_modern_progress_test
ctest --test-dir build/world/native -R 'world_m28_(scarab_world|modern_progress)$' --output-on-failure
```

Still unproved for production: exact AI movement/collision and burrow
timing, whether/how the documented Super summons obtain targeting and reward
eligibility, replacement frequency/conditions for Golden Scarab, official
contribution and rank/drop-roll logic, and 35-compatible client entity/profile
transport. This test does not add a golden replacement, enable the Pyramid
spawn table, set a live loot policy, or change the ordinary CF entry. The
[community Scarab description](https://florrio.wiki.gg/wiki/Scarab)
is context for future comparison, not used as an authoritative timing/odds source.

## 35 public display rarity slice

This addition uses the public stock binary's display catalogue only, not
an official session. [35adb4f JavaScript](https://static.florr.io/35adb4f26da97ae97769676c24d3f4136108e638/client.js)
and [Wasm](https://static.florr.io/35adb4f26da97ae97769676c24d3f4136108e638/client.wasm)
are pinned by SHA-256 in a static-only browser test. The test serves four
loopback files, rejects all other requests and sockets, and calls the
stock display catalogue export for IDs 85 and 86 only. Both display the
same nine numeric rows, all Normal damage against Armored bodies.
For example, Unusual is **75 HP / 30 contact damage / 2 armor** and Super
is **87,480,000 / 21,870 / 583**. Display slot 8 is preserved as evidence;
slot 9 has no numeric tooltip. Neither is mapped to Eternal or Unique
in this isolated authority without better evidence.

The experimental native catalogue now instantiates both mobs at
Common through Super, not just Common. Tests check all 16 real actor
profiles and the unsupported CF projection for each. Both freshly
spawned Unusual mobs take a real normal Basic collision for 8 HP
(75 to 67), while the separate original Common combat, selected 1/10
personal pickup, receipt replay and SQLite failure rollback still run.
No rate, AI timer, hitbox radius, wild spawning, XP or alternate-rarity
settlement is assigned. No project launcher uses this private fixture.

```sh
WORLD_MODERN35_ASSETS=/path/to/35adb4f WORLD_BROWSER=/path/to/chromium \
  node --test tests/candidate/modern35-scarab-static-display.browser.test.mjs
cmake --build build/world/native --target world_m28_scarab_world_test world_m28_modern_progress_test
ctest --test-dir build/world/native -R 'world_m28_(scarab_world|modern_progress)$' --output-on-failure
```
