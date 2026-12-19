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

## Latest saved CF runtime: `75c986902d2eb78776daccb116bf2c18f807fc37`

The pending public m28 fresh-Garden Ready queue shares the next existing authority step. In local native regressions three fresh Ready requests inserted zero extra world steps instead of three; all three entered on one shared step with first-life protection. Cancellation, disconnect, living reconnect, respawn, non-Garden entry and the legacy default path were covered. Two actual CF guests separately passed local movement, two-way nearby chat and same-account restart/rejoin. This is not a wall-clock latency guarantee, and does not alter the 50 ms simulation budget, ecology or the legacy route.

- Hornet `5236a5b` and Wasp `6e53896` separately passed actual local CF projectile sampling (7 and 12 consecutive attach-to-detach observations, respectively). The normal tail projectile stayed; canvas footage did not confirm the warning tail animation. Neither result is official 35 play.
- **One complete nine-player native CF replay passed on the exact Ready-queue runtime (`75c9869`).** Local test 1/1 in 89.43 s: all nine moved within 4.5 s (slowest 4.026 s), one Garden scene showed all nine alive and full health, and the ninth really closed (eight online) then rejoined with the same account and native handle, moving again in 1.218 s. The original pair kept their sockets and moved; two-way nearby chat passed before and after. Local direct health was 20/20 HTTP 200, slowest 729 ms. This is a single repeatable local run, not proof of sustained capacity or of which change reduced the delays. Earlier `5236a5b` had one pass and one timing miss; `6e53896` passed movement but timed out before opening the chat input, so that run never sent chat or reached the ninth-client rejoin.
- For the delay investigation, the local 1/3-client authority probe found that warm three-client normal simulation plus projection was already at about 52–54 ms p95 in its 250% Garden fixture. This is not a production or browser benchmark. The Ready change removes extra synchronous steps on fresh admission; sustained-load performance is still unverified. No Hong Kong service or route was changed, and official 35 guest/world acceptance remains blocked.

## Earlier saved CF source: `ff78ba9180a935738e9e5ac7ec76eb5baed3d768`

This is the exact combined runtime for local CF checks only. It adds a new-server-only transfer-confirmation index and Super Wasp brood behavior ported from upstream historical evidence. A wild Super Wasp gives a 0.8 s warning, spawns one offspring per completion, and maintains at most two living direct offspring. Mere range departure does not reset an active warning; invalidation such as death or protection cancels it. This distinction follows the upstream reconstruction and is not a 35 official-server observation.

- Six local native CTest suites passed, including 11 candidate route stages, nine-map lifecycle, multiplayer saves, behavior, combat and the legacy `world_transfer` regression.
- Two genuine CF browser guests passed two separate local runs: active movement/chat and reboot rejoin (35.21 s), and concurrent Ready followed by Garden → Desert → Garden (44.52 s). Four cross-map chat messages did not leak. Both sockets stayed intact across map transfers; after gateway restart both guests resumed their original identities, movement and two-way chat. A separate sequential-Ready attempt did not establish initial mutual visibility; it is not counted as a successful route.
- **Nine-player gate not requalified.** Both nine-browser attempts on the transfer-only intermediary missed one client's 4.5-second movement assertion, despite observing nine online. The exact combined build did not run a completed nine-player case. The successful previous `64348b8` result below cannot clear this gate.
- On the latest normal public recheck, [florr.io](https://florr.io/) still offered client `35adb4f`, and the normal guest click remained at Connecting without a world session. New upstream [`676ffbc`](https://github.com/xcx0902/florrio-world/commit/676ffbce19aa7b6da96ee091482ead4eed5dc6b4) adds behavior and performance work, not a verified matching 35 guest/world deployment. No Hong Kong service was changed.

## CF-compatible handoff: `64348b8`

**Eligible for isolated CF staging only. Not deployed, not 35adb4f.**
Use source `64348b8f77da3b8e29a12ade5c875174f379e5ad` and verified
client assets for `cf6185d2dc13ee53eb001bc77cf608c2106c6e61`.
Treat each line below as scoped evidence, not a blanket release pass.

| Gate | Observed and repeatable | What it does not clear |
| --- | --- | --- |
| Native CF routes and saves | Earlier pinned [native portal matrix](m28-native-portal-matrix.md) covers six routes; separate real Desert/Hel exits and the [initial-entry lifecycle checks](m28-first-entry-protection.md) cover a living return to Garden, protection expiry and rejoin. Two actual CF guests on the same gateway runtime also moved, shared nearby chat and restored independent saves after process restart using the [active-pair test](../../tests/candidate/native-multiplayer.browser.test.mjs). | Not 35 gameplay, a physical Safari pass, or proof that private Pyramid/Crystal test routes are enabled on the public router. |
| Exact-head public CF play | At clean `64348b8`, nine distinct guest saves, nine moving living flowers in one native Garden snapshot, 9/9 own-client live reads within 22ms, then a real ninth-tab close (server roster 8) and same-account return. The first two game sockets stayed open and nearby chat worked in both directions before and after. Full TAP and the temporary replay driver are retained in the candidate evidence bundle (32.835s test duration). | Short local window, not sustained nine-user load in Hong Kong. The [older admission-pause/capacity matrix](m28-local-public-player-count.md) is separate and was not rerun on this head. |
| Candidate mechanics | See the scoped [Corruption/Crown](m28-corruption-summon-ownership.md), [Blood Stinger](m28-blood-stinger-evidence.md), [Scarab](modern35-scarab-world.md) and [audio](m28-native-match-audio.md) checks. | Tooltip and isolated authority tests do not prove current official hitboxes, enemy AI/drop rates, mitigation order or audible 35 gameplay. |
| Go/no-go on the intended host | Apply the [dual-service checklist](cf6185d2-hong-kong.md#发布前) on a separately authorized HK staging route first. Require the expected build, asset pins and service role; working TLS and gameplay WebSocket; then genuine guest → Ready → living native scene, movement/chat, exit and restart/rejoin with the same save. Compare the old endpoint's version and working socket independently. | **HTTP 200, a title, or even a Ready button alone must never promote a build.** The [rehearsal](m28-local-release-rehearsal.md) deliberately rejected HTTP 200 with the wrong single-guest role. Do not expose the loopback test gateway or its admin routes as a production service. |
| Independent backup and rollback | Before any cutover, record separate executable/config/route pins, process users/ports, state roots and backup destinations for both services. Back up each applicable owner and guest database consistently via SQLite's online backup API, not by copying a live main file. Check backup integrity and hashes, then restore and rejoin on disposable copies. If new validation fails, close the new entry; revert **only the new** route, binary/config and verified matching snapshot into an isolated state root. Reopen the new entry only after its smoke passes. Leave old service, route and data untouched. | The [two-service local rehearsal](m28-local-release-rehearsal.md) preserved the old live socket and old database while recovering one CF owner; it did not rehearse all guest stores or a real HK cutover. |
| 35adb4f release stop | The [historical normal-entry check](modern35-normal-entry.md) observed the native 35adb4f title and Connecting, not a match; upstream [a0abfa70](https://github.com/xcx0902/florrio-world/commit/a0abfa70a45b0aff070b3277db6d0ec4998b8ddf) did not provide a matched guest/world implementation. | Require approved distribution/configuration, a normal supported matching guest/profile/world path, real first-match input and play, and native regression evidence on that build. No imported identity or protocol substitution can clear this gate. |

### Re-run locally, with disposable profiles only

Use [the repository prerequisites](../../INSTALLATION.md), a local Chromium,
and the verified CF assets. Treat skipped cases as unverified.

```sh
B=build/cf-candidate
cmake -S . -B "$B" -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON -DWORLD_ENABLE_CF6185D2_LOCAL_GATEWAY=ON
cmake --build "$B" --target world_cf6185d2_local_gateway \
  world_cf6185d2_multimap_test world_cf6185d2_local_save_test world_cf6185d2_lifecycle_test
ctest --test-dir "$B" -R '^world_cf6185d2_(multimap|local_save|lifecycle)$' --output-on-failure

export WORLD_BROWSER=/path/to/chromium WORLD_CANDIDATE_ASSETS=/path/to/verified-cf6185d2
export WORLD_CANDIDATE_GATEWAY_BINARY="$PWD/$B/world_cf6185d2_local_gateway"
WORLD_CANDIDATE_ACTIVE_PAIR=1 node --test tests/candidate/native-multiplayer.browser.test.mjs
node --test tests/candidate/native-voluntary-quit.browser.test.mjs
# Temporarily place the exact-head nine-guest driver from the evidence bundle here:
node --test --test-reporter=tap tests/candidate/m28-nine-living-native.browser.test.mjs
```

Use the [local rehearsal invocation](m28-local-release-rehearsal.md#repeat-on-a-local-development-computer)
for the distinct old/new rollback check. These are local validation commands,
not a deployment procedure.
