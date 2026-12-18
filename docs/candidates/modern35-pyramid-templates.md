# Pyramid map and native Scarab spawn templates

This is an offline migration step, **not** a playable map or deployment.
It tests the original shipping map generator in the pinned CF and 35adb4f
binaries, independently of the server's rules. No game session, account,
traffic capture, or change to the official game is involved. The binaries
and map output are not part of this patch. Only two local function exports
are added in memory. The allowed external dependency is the matching
JavaScript build's normal memory-copy operation; there are no network,
identity or storage imports available to the map generator.

At seeds 0, 1, 42, 77, 314159 and 4294967295, the complete 63×63 floor
and wall layer hashes match between clients, with 3,066 occupied wall
tiles per seed. Both pinned clients carry the same collision tilesets.
Seeds 1 and 77 additionally match the older upstream [independent layer
hashes](https://github.com/xcx0902/florrio-world/blob/a0abfa70a45b0aff070b3277db6d0ec4998b8ddf/docs/protocol/evidence/pyramid-map-audit.json).
The whole map was **not** unchanged:

| Generated region type | cf6185d2 weights | 35adb4f weights |
| --- | --- | --- |
| Normal (77 regions across the six seeds) | Mummy 10, Tomb 1, Nazar 1 | Mummy 10, Tomb 1, Nazar 1, **Scarab #85 1** |
| Special deepest-region template (one per seed) | Super Pharaoh only, capacity 1 | Unchanged |

The reviewed row fields for each region (capacity, difficulty, number of
triangles, area, force/max rarity) match for all 83 pairs. The local map
migration adapter checks the old row shape before adding #85; it cannot
modify Desert, Rift Pyramid, a boss-only row, unknown or already patched
pools. These are *relative template weights*, not player-observed global
frequencies. Golden Scarab #86 is not directly listed in these pools; this
says nothing about replacement rules, drops or server RNG.

Run with existing, legally obtained, exact stock files:
```sh
WORLD_CANDIDATE_ASSETS=/path/to/cf WORLD_MODERN35_ASSETS=/path/to/35 \
node --test tests/candidate/modern35-pyramid.test.mjs
```

A full activation still needs the candidate's dynamic-map creation,
supported stock entry and return, world visibility, authoritative regular/rare
Scarab behavior, combat and loot, life/reconnect and isolation, and the matching
35adb4f guest/profile/world flow. Do not send unsupported entity IDs to
the compatible CF client. No assumption is made about seeds not sampled.
