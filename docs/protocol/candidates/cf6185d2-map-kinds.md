# cf6185d2 native map identifiers

The 30-entry map-name pointer table starts at Wasm linear memory `4524880`.
Read u32 little-endian pointers from the verified build's active data, then the
zero-terminated names they reference. The first index is zero; a `0xffffffff`
follows index 29. These IDs go in the sparse map-resource field 50. The
`map-N` strings in embedded `m28n.json` are discovery groups, **not** these IDs.

| Native kind | Map key | Discovery group |
| ---: | --- | --- |
| 0 | `training_grounds` | `map-0` |
| 1 | `garden` | `map-0` |
| 2 | `desert` | `map-1` |
| 3 | `ocean` | `map-2` |
| 4 | `jungle` | `map-3` |
| 5–6 | `a`, `b` | not standalone |
| 7 | `ant_hell` | `map-4` |
| 8–12 | `ant_hole1` through `ant_hole5` | not standalone |
| 13–15 | `pvp1` through `pvp3` | not standalone |
| 16 | `hel` | `map-5` |
| 17 | `sewers` | `map-6` |
| 18 | `worm` | not standalone |
| 19 | `factory` | `map-7` |
| 20 | `pyramid` | `map-8`; no embedded TMJ |
| 21 | `crystal_room` | `map-0` |
| 22 | `br/main` | `map-9` |
| 23–24 | `br/ant_hell`, `br/factory` | not standalone |
| 25 | `br/hel` | `map-5` |
| 26–27 | `br/ocean`, `br/sewers` | not standalone |
| 28 | `br/pyramid` | no embedded TMJ |
| 29 | `br/victory` | not standalone |

Decoded all 29 embedded `.tmj` files and compared them to the Dec 4 client
snapshot as JSON. All were structurally equal (14 files changed only their raw
representation). `tiles/tileset.tsj` changes eight tile image references, not
the tile geometry or collision object groups. `pyramid`/`br/pyramid` are present
in the identifier table but lack embedded TMJs; their resource names do not
prove that a local server can produce their maps or instances. The embedded
`maps/battle_royale.tmj` is not another entry in the map-name pointer table.

## Isolated visual smoke

```sh
c++ -std=c++20 -O2 -Iserver tests/native/cf6185d2_map_visual_fixture.cpp -o /tmp/cf-map-visual
WORLD_CANDIDATE_ASSETS=/path/to/cf6185d2 \
WORLD_BROWSER=/path/to/chromium \
WORLD_CANDIDATE_BOOTSTRAP_BINARY=/path/to/world_cf6185d2_bootstrap_fixture \
WORLD_CANDIDATE_MAP_BINARY=/tmp/cf-map-visual \
  node --test tests/candidate/native-map-render.browser.test.mjs
```

Each case runs the original verified client in its own fresh offline browser,
uses the compiled map's spawn point, clicks the native Ready control, and
checks the received region kind, the rendered map label and a centered player.
The switch cases independently replace the Garden region and actor with
each of the seven other enabled destinations at epoch 1/tick 4. They preserve
the camera handle and check updated generations and rendering on the same
map socket. These cases exercise synthetic map baselines and projection
switching, not actual discovery, portal travel, multiplayer, map simulation
or public server availability.
