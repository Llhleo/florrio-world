# Stock-compatible native routes (cf6185d2), December 19

This diagnostic compares the private authority on branch m28-official-audit with its compatible browser build **cf6185d2**. It is not a 35adb4f roundtrip, an official gameplay recording or a release approval. Network traffic is contained in memory; the returning guest is synthetic. No production service or save is accessed.

All six destinations have a natural-population case. Desert, Ocean, Sewers and Jungle use an ordinary fresh guest. The higher-threat Ant Hell and Factory gates use a synthetic level-200 guest with normal level-derived health and no extra immunity. Those two destinations are additionally tested with a fresh character and controlled wild population, retaining the combat opponent. After a test-only staging step just outside each real entrance, all movement, attacks, Continue and Ready actions come from the native browser controls. The authority alone charges and transfers the flower. A controlled, 100-HP target is inserted at the destination. The test requires matching client and authority HP after a real hit, visible player pixels, authoritative death/respawn and successful reload into the same life and map. It does not claim a walk all the way from spawn, natural enemy difficulty, long-term persistence or physical iOS testing.

| From Garden to | Native route, combat, respawn and rejoin | Hit and client health byte |
| --- | --- | --- |
| Desert | pass | 100 → 90; 230/255 |
| Ocean | pass | 100 → 90; 230/255 |
| Sewers | pass | 100 → 90; 230/255 |
| Jungle | pass, with a camera-edge-aware pointer | 100 → 90; 230/255 |
| Ant Hell | pass with wilds at Lv200; also pass with controlled population at Lv1 | 100 → 90; 230/255 |
| Factory | pass with wilds at Lv200; also pass with controlled population at Lv1 | 100 → 90; 230/255 |

**What failed in the first run:** at the far right of Garden the camera is clamped and the flower renders near x=1130 on a 1280-wide canvas instead of at x=640. Steering relative to viewport center made the automation move away from the Jungle entrance. The corrected driver observes the actual on-screen flower at the boundary, points relative to it and confirms the native Jungle region. This is a driver correction, not a change to player input or the game camera.

The staged fresh novice was killed by natural enemies near the Ant Hell and Factory entrances. This is **not proof of novice survivability in wild populations**. The additional level-200 natural-population cases advance only the local synthetic account with the regular level mechanism so that those crowded routes can be exercised without turning off enemies, contact damage or death; the controlled-population cases isolate entrance handling from wild encounters. To keep the test honest, empty-world setup is applied before the guest transfers; otherwise the test fixture silently moved the arriving flower to a distant map spawn. A guard rejects a large change in coordinates during the camera fade. No live rule, spawn policy, map or client binary is changed. Do not switch builds or deploy based on this baseline.

Run the opt-in browser test with the pinned assets and locally compiled candidate authority:
```sh
WORLD_BROWSER=/path/to/chromium WORLD_CANDIDATE_ASSETS=/path/to/cf6185d2 \
WORLD_CANDIDATE_AUTHORITY_BINARY=/path/to/world_cf6185d2_authority_replay \
WORLD_CANDIDATE_PORTAL_TRIAL=1 node --test tests/candidate/native-portal-lifecycle.browser.test.mjs
```
