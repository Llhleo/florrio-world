# cf6185d2 collision calibration: authored geometry versus server behavior

## Evidence already verified

- The public SVG fits preserve the exact observed diagram identity, not an
  exact world hitbox. [Square](https://florr.io/mobs/collisions/18.svg) and
  [Assembler](https://florr.io/mobs/collisions/75.svg) now each have four
  rounded side pieces plus a center circle. Their fitted ratios differ.
  The other 82 SVGs matched the archived source by SHA-256 (with 33
  noncircular). Source digests and coordinates are frozen in
  [public-mob-diagrams.json](../data/collisions/public-mob-diagrams.json).
- All 29 embedded Tiled map documents were equal as parsed JSON between the
  client shipped in Hong Kong (`367f7f58cf1d58cdab9c5375804f83d84adb471f`)
  and the observed `cf6185d2dc13ee53eb001bc77cf608c2106c6e61` client.
  Fourteen are byte-different, but no tile references, shapes or property
  values differ after parsing.
- Both embedded tilesets were compared. The diagonal tileset is byte-equal.
  Eight entries in the standard tileset (57, 74, 76, 81, 83, 92, 101, 114)
  change the **image path only**. Each tile's collision objectgroup was equal.
  The older upstream `52618cae` comparison reaches the same conclusion.
  This does not establish live server terrain enforcement or collision rules.

[Static verification output](hitbox-cf6185d2-terrain-evidence.json) freezes all
31 authored map/tileset comparisons. The inspected cf client WASM SHA-256 is
`bdb01c53285ef8b3cf8b70556845f896b289772119faecc5dd513df77a838959`.
[The private original-client manifest](../reference/client-manifest.json)
identifies the older input. In a scratch directory containing the exact
public `client.wasm`, reproduce without running the original client:

```sh
python3 tools/client/inspect_client.py --snapshot /path/to/cf6185d2 --skip-js-audit
python3 tools/mobs/hitbox_calibration.py terrain \
  reference/2026-12-04/embedded /path/to/cf6185d2/embedded
python3 tests/mob_hitbox_calibration_test.py
```

## Quantitative diagram probes

The probe tool intersects a ray with the union of all fitted, petal-expanded
capsules. It reports the outer boundary for an approach inward from far away;
it is not assuming a convex or a solid outer circle. Coordinates here use
**candidate diagram units**, not published world units. (0°) is diagram
`+X`, (90°) is diagram `+Y` (down). A zero-radius reference probe gives:

| Target | +X | 45° | +Y | −X | −Y |
| --- | ---: | ---: | ---: | ---: | ---: |
| Beetle | 1.087504 | 0.995411 | 0.837503 | 1.087504 | 0.837503 |
| Square | 0.913340 | 1.198460 | 0.913340 | 0.913340 | 0.913340 |
| Scorpion | 1.087497 | 0.841107 | 0.849898 | 1.287489 | 0.849898 |
| Starfish | 1.675041 | 0.826035 | 1.213537 | 0.638003 | 1.213530 |
| Leafbug | 1.360004 | 1.020485 | 0.790007 | 1.100020 | 0.790007 |
| Bush | 1.079453 | 0.936289 | 1.183335 | 1.079449 | 0.737237 |
| Assembler | 0.900020 | 1.180764 | 0.900020 | 0.900020 | 0.900020 |

For a nonzero probe radius in the same candidate units, use:

```sh
python3 tools/mobs/hitbox_calibration.py rays 10 18 22 29 43 51 75 --petal-ratio .1
```

Expanding a shape by a petal radius does **not** imply adding that radius to
the table boundary along every ray. The expansion is applied to each
capsule and the radial intersections are then recomputed.

## Gate for an official-world match

No official damage/collision sample is included here. These observations need
to be captured in normal official play, with footage and timestamps; a local
browser using a copied WASM does not count. Independently document uncertainty
from zoom, client interpolation, movement per tick and visible geometry.

| Separate experiment | Measurable comparison |
| --- | --- |
| Damage geometry | In an open area, use exactly one ordinary contact petal with no auto damage, aura, poison, summons or ranged shots. Repeatedly bracket first damage and a clear miss on a healthy Beetle's tip versus flank. Use a known round mob as a control; record the mob/petal rarity, projected centers and observed damage/HP change. |
| Scale | With a narrow stationary-boundary bracket, repeat on two rarities of Beetle and Leafbug and with two petal sizes. Use a verified frame scale (e.g. a terrain edge of known length at fixed zoom), not the image's 300 SVG unit canvas. Compare fitted offsets separately across sizes; if the two petal probes cannot isolate capsule inflation, retain a scale interval rather than a point. |
| Axis and rotation | Use Leafbug/Scorpion fore versus aft, including opposite diagonal headings (not just cardinal headings of a symmetric Beetle). Isolate follow/speed movement from the pose. Bush's diagram gives contrasting +Y/−Y extents, which can discriminate mirror candidates when its orientation is identifiable. Use Quasi-stationary and turning cases separately; the Scorpion tail animation may change the state being tested. |
| Multi-part but solid? | For Starfish compare an arm tip with an intervening opening; for Square/Assembler compare an axis to a diagonal corner. At a fixed pose and zoom, record both an inside-boundary hit and an adjacent outside miss. This rules out filling the entire outer radius or copying one shape for both IDs. |
| Push and walls | With damage measured separately, record the onset of body displacement and approach the same obstacle with front/side orientation. Then run a wall-only traversal with no mob. A damage event is not displacement, and unchanged authored Tiled geometry does not imply identical slide, movement or clipping behavior. |
| Held-out check | Recheck a second mob family/map and changed pose not used to fit scale or orientation. Keep ally, wall-only, damage-only, ground petal, projectile and contact trajectories in separate rows; quiet rows without independently observed contact cannot establish exact thresholds. |

When the same observations fit multiple scale/angle/handedness hypotheses,
or only establish a bracket, report it as unresolved. The development-only
experiment stays disabled by default; this evidence does not authorize
applying its diagram transform in production.
