# Pyramid: offline geometry, transfer and render boundaries

- Physics uses the exact 35adb4f wall layer, a tileset checked against both shipping builds,
  and the same C++ GardenMap spatial index, collision tests and swept-disc movement as the
  game. Seeds 0, 1, 42, 77, 314159, and 4294967295 yield six distinct room graphs;
  every graph connects all 225 rooms and has 226 open and 194 closed adjacent-room passages.
  Both directions and independent 64-unit movement steps agree with the long sweeps.
  Seeds 1 and 77 additionally match the independent upstream wall-vertex hashes
  [frozen on 52618cae](https://github.com/xcx0902/florrio-world/blob/a0abfa70a45b0aff070b3277db6d0ec4998b8ddf/docs/protocol/evidence/pyramid-map-audit.json).
- Transfer exercises the ordinary C++ WorldRouter **in a disposable process** for seeds 1
  and 77. A synthetic player starts in the authored Desert; the test places it on gate
  458, waits for the normal charge, uses actual movement inputs to leave the arrival gate,
  disconnects and reconnects to the same living player, and walks back to Desert. It
  checks equipment, HP on arrival, nickname, level, connection ownership, old-body
  removal and no immediate rebounce. The return gate is **staged from upstream's historical
  location**; its 35 live server behavior wasn't observed. Destination receipts are simulated
  in this test, not collected from a browser. No monsters or loot are seeded in the maze.
- CF Chromium separately clicks the stock Ready UI and renders Pyramid (region kind 20,
  seed 1), then checks independent simulated Desert–Pyramid region switches in both
  directions, each using one existing map socket. This uses CF, **not 35** and **not**
  the above running WorldRouter.

None of these tests changes the production map index. No original game assets or generated
maps are checked in or served; run using existing, legally obtained pinned files.

```sh
cmake --build build/world/native --target world_m28_pyramid_walk_fixture world_m28_pyramid_transfer_fixture
WORLD_CANDIDATE_ASSETS=/path/to/cf WORLD_MODERN35_ASSETS=/path/to/35 \
WORLD_PYRAMID_WALK_BINARY="$PWD/build/world/native/world_m28_pyramid_walk_fixture" \
WORLD_PYRAMID_TRANSFER_BINARY="$PWD/build/world/native/world_m28_pyramid_transfer_fixture" \
node --test tests/candidate/modern35-pyramid-walk.test.mjs
```

A production switch is not warranted: same-seed lifecycle allocation/persistence across
parties and restarts, host-to-client seed projection, supported 35 guest/profile/world
handshake, actual native combat/Scarab entities and safe rewards still need integration.

## Combined stock CF browser and real authority

`node --test tests/candidate/native-pyramid-authority.browser.test.mjs` uses
`WORLD_CANDIDATE_ASSETS`, `WORLD_MODERN35_ASSETS`, `WORLD_BROWSER`, and
`WORLD_CANDIDATE_AUTHORITY_BINARY` (the built
`world_cf6185d2_authority_replay`). It starts the replay executable in private
`--pyramid-stdio` mode, never the candidate's network gateway.

The test uses a non-default maze seed, 77. Its wall geometry is generated from
the pinned 35 build, checked to match CF, and passed only to the disposable
authority. The ordinary map index must **not** contain Pyramid. Seed 77 is
locked to the registered collision resource and that resource supplies the seed
on the wire. The fixed Desert still uses 1. No public listener, live account,
saved progress, 35-only Scarab entity, or newly published official assets are involved.
The temporary local geometry file is removed after the run.

In the real CF browser, a fresh guest clicks Ready in Desert. Test setup places
the flower outside the real existing Desert gate, then the browser alone drives
all movement. It walks through the gate, receives Pyramid (kind 20, seed 77) on
the same connection, runs into an actual wall, and walks back through the staged
historical return gate using the normal charge. Both destinations acknowledge
the transition over that socket; the second charge does not bounce the actor
back. This is one real browser-to-authority exercise, not the earlier
independent projection and simulation checks. It does **not** walk the full
overworld from the default spawn, activate the maze in ordinary service, or
qualify the 35 client's own guest/profile/world transport. Production seed
creation/persistence and ecology including #85 combat and loot remain separate.
