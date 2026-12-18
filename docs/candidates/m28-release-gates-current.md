# m28 release gates — December 19 (China time)

**Do not promote this branch as the current official game.** This is
candidate source with an isolated CF-native integration, not 35adb4f
guest/profile/play qualification. No production route or account data was
changed. The independently running old service was not used or restarted.

## Private route proof: Crystal Room

The pinned compatible CF client's native resource table identifies
`crystal_room` as kind **21**; `map-0` is a discovery grouping, not the
resource ID. The exact authored room and geometry are packaged already
(20 collision polygons). The static edges are Garden #267
`to_crystal_room` → Crystal Room #6 `from_garden`, and Crystal Room #1
`to_garden` → Garden #267. Both public client snapshots' room resources
match. These facts establish the files and endpoints, not release
eligibility or behavior on the official server.

The new private test process checks the ordinary router has not loaded the
room, then registers the checksum-verified authored resource only in that
process. Asset requests stay in memory and the CF JS uses the existing
local-origin adapter; native controls and the pinned Wasm are unchanged.
After one setup just outside the Garden door, a temporary player uses the
actual native guest, Ready, mouse input, two timed transfers, and the
real authoritative world for collision. The room displays kind 21 at
`(1536,2304)`; the same player walks 226 units to the wall at x≈1762,
then returns through the authored room door. The detached return life
lands at the authority's free location `(31688,20736)`, 200 units east
of the destination warp, not inside its trigger. Both projection receipts
complete on the same socket, without a health change or bounce-back.
The smoke did not exercise two-player admission.

The room remains disabled in `data/maps/index.json`. The source asset
explicitly marks it instanced and indicates player collisions. This QA
fixture uses one private guest with controlled empty ecology and does not
implement or assert official eligibility, party assignment, expiry, PvP,
forced-rank Crystal combat, unlock or reward. The latest 35 client was not
connected to this fixture. Do not put this test registration into a public
router or use it as evidence of normal official entry.

## Evidence status

| Gate | Verified | Release condition still open |
| --- | --- | --- |
| Public original and upstream | Dec 18 UTC direct official visit confirmed the 35adb4f home asset, showed the official canvas changelog, and remained at Connecting after ordinary Play as guest. GitHub upstream remains a0abfa70 with its older declared application generation. | Normal permitted guest/profile/world pairing for 35, and distribution permission/configuration for the intended host. A static asset hash or older server protocol is not an entrance. |
| Genuine compatible gameplay | Existing six-map native lifecycle and separate Hel; actual CF controls on Pyramid and Crystal Room reach their test routers and return. Pyramid walls/seed validated; two separate saved members reopen on the same checked seed. [Local two-browser map chat and exit](m28-native-multiplayer-map-chat.md) covers selector transitions and the compact Abandon fix. | 35 first real match and every required map; deployed party/instance allocation and original door access are not inferred. |
| Corruption and summon ownership | [Actual two-owner egg combat and native CF projections](m28-corruption-summon-ownership.md) verify Garden cooperation, neutral and enemy tiers, and Hel. Candidate Crown removal deletes only its own real summons from both streams. | Official current damage rules and a genuine 35 game session are separate. |
| Equipment and new settlement | CF equipment↔talent preset changes, existing 5-second protection, local Relic heal sharing, initial heal charge, mounted missiles, Mummy/Pharaoh, and actual offline Scarab defeat, personal pickups and reopen have focused tests. | Live 35 wire and match rules, Scarab AI/exact official drop probabilities, hosted client compatibility and 35 native in-match sound. [CF audio play audit](m28-native-match-audio.md) found no original CF in-match sound to port. |
| Public multiplayer | [Nine native local players](m28-local-public-player-count.md) were simultaneously in a playable Garden. Pausing new admission rejected one new request without kicking existing players; one guest left and rejoined the same save. | Real HK capacity, sustained production load and supported 35 gameplay are not inferred. |
| Web and production | [CF Chromium touch and Linux WebKit](m28-mobile-client-check.md) independently use temporary guests; both reach Desert and return on one native connection. The candidate segment-only visibility optimization does not change authoritative tick timing. [Two-service local upgrade/rollback](m28-local-release-rehearsal.md) preserves the old live socket and byte-identical old database. | Supported Android/iOS/browser entrance (physical Safari specifically untested), separate disposable HK staging process/store/configuration, monitored rollback and unchanged old-service verification. |

Existing known build-pair supported entry remains a release stop; see
[normal guest gate](modern35-normal-entry.md). No latest-build authentication
bypass, imported player identity, or production change belongs in this audit.

```sh
WORLD_BROWSER=/path/to/chromium WORLD_CANDIDATE_ASSETS=/path/to/cf6185d2 \
WORLD_CANDIDATE_AUTHORITY_BINARY=/path/to/world_cf6185d2_authority_replay \
node --test tests/candidate/native-crystal-room-authority.browser.test.mjs
```
