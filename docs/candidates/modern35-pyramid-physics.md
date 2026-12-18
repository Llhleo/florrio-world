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
