# 35adb4f client boundary (2026-12-18, isolated)
The stock JS/WASM referenced by [florr.io](https://florr.io/) and identified by
the SHA-256 pair in [the audit](m28-official-audit-2026-12-18.md) were run
unchanged in Chromium. Scoped in-memory discovery/latency fixtures only. No
official multiplayer server, real credentials, existing profiles, or live m28
were contacted. Desktop 1280×900 and simulated touch 428×744 entered the
stock guest workflow and emitted the new 86-byte fresh greeting, opcode 48.
The resource and protocol version strings both differ from cf6185d2.
The diagnostic recognizer for the new pair is **not** linked into a game
service. The current game service rejects the new pair; an opcode or UI
match is not profile, snapshot, movement, combat, save, or Safari evidence.

## Catalog comparison
Both clients ran the public catalog APIs in the browser; IDs are the stock
internal IDs. Assets, raw tables and the game scripts are not distributed.
- Petals 119 → 120: #120 `crystal` (Crystal Shard). Common normal HP 5,
  normal damage 10, recharge 2.5 s. Damage and HP scale ×3 through rank 8.
  Only Dust's damage differs among pre-existing petals; m28 already has that
  earlier update. Relic text changed per the earlier audit, but its published
  catalog row did not: no healing-share formula can be inferred here.
- Mobs 73 → 75: #85 `scarab`, #86 `scarab_golden`. Both display Common
  armored HP 20 and normal damage 10. Their Crystal entry has baseChance 1
  and count 1 versus 10. Not a claim of ten guaranteed in-game drops.
- For the 73 existing mob rows all 174 existing drop entries now say
  `count: 1`. Once this addition is accounted for, only Rock (#1, blunt
  → normal displayed damage type) and Fly (#42, four times the displayed
  HP, evasion ~90% → ~60%) changed, each across nine stat-bearing ranks.
  These are client displays, not measurements of official server settlement.
- 96 talents in both: all exported talent rows match. This does not rule
  out behavior/UI updates such as talent/equipment loadout linking.
- No profile, save, raw-asset publication or production pin changes. Next
  gate is a separate latest-build bootstrap/profile roundtrip with synthetic
  saves, then actual spawn, inputs, combat, relog and coexistence regression.

## Reproduce
Supply your own pinned source files (`client.js`, `client.wasm` in each
directory). Reuse the project's Playwright dependency and a local Chromium.
The browser suite skips if any required input is missing. All URLs are handled
in memory, no HTTP/WS passthrough; every run starts without cookies or storage.
```sh
WORLD_MODERN35_ASSETS=/path/to/35adb4f WORLD_CANDIDATE_ASSETS=/path/to/cf6185d2 \
WORLD_BROWSER=/path/to/chromium node --test tests/candidate/modern35-client.browser.test.mjs
c++ -std=c++20 -Iserver tests/native/modern35_guest_probe_test.cpp -o /tmp/modern35-guest-test
/tmp/modern35-guest-test
```
