# cf6185d2 local mechanics conformance

The **loopback-only candidate gateway** now applies the [observed tooltip
coefficients](../combat-multipliers-cf6185d2.md) and the [diagram-derived
petal contact models](../experimental-petal-hitboxes.md) in its actual
`GardenAuthority` simulation. The primary Garden and every lazily created
destination use the same initializer, including when an isolated save is
resumed. Neither the old host nor the defaults of a plain `WorldInstance`
change. No save migration or public activation is involved.

Build and run locally:

```sh
cmake --build /path/to/build --target world_cf6185d2_mechanics_test
ctest --test-dir /path/to/build -R '^world_cf6185d2_mechanics$' --output-on-failure
```

The test opens a clocked session with natural ecology and sends profile and
Ready commands. It arranges a single Common Iris contact and counts exactly
one direct hit plus ten poison ticks. With armor set to zero to isolate
target **type**, the observed HP deductions are:

| Target | Direct (Soft) | Poison (10 ticks) |
|---|---:|---:|
| Ladybug (Normal) | 5 | 11.6667 |
| Beetle (Armored) | 2.5 | 8.1667 |
| Ant Hole (Tough) | 3.5 | 8.1667 |
| Jellyfish (Soft) | 6.5 | 15.1667 |

The regression checks all 24 coefficients in each of eight enabled maps.
On Ocean, a catalog Super Starfish receives one hit at each of five arm
positions (1.4 times the local base radius), and none at five inter-arm
positions (0.9 times that radius), using Basic-sized orbiting probes.
Collision events, damage events and HP are checked together. Independent
plain worlds still exercise the neutral, circular baseline and the two
sides of a modeled Beetle flank.

The 35 modeled shapes affect eligible friendly petal contacts, **not**
player bodies, ranged projectiles, terrain or every monster. The world
scale, rotation, mitigation order, rounding and timing are private-server
simulation choices, not measurements of the official server. These checks
do not validate Fossil mechanics or open the release gate.

## Candidate-only launched damage

The candidate separately opts in to typed damage for launched player
petals. This does **not** change projectile geometry. At contact the engine
keeps the attack label on the queued hit, because a spent shot can disappear
before HP settlement. The normal damage path still applies the coefficient
only once. Summon and hostile shots, unknown labels, and unrelated visual
effects do not acquire the source petal's type.

With the staged catalog, a single Common Peas shot deals 18.75 to Normal
and 9.375 to Armored; a Common Grapes shot deals 3.75 and 1.875 respectively.
Grapes' separate [total, DPS] pair now uses the catalog's normalized DPS and
duration rather than a nonexistent scalar. A single Common dose against
Armored deals 25 × 0.70 = 17.5 over about 0.7 seconds. These are simulation
checks against the recorded client numbers, not official server captures.
The native regression also compares real launches of Peas, Grapes, Missile
and Blueberries using the same base catalog with the option off and on.

## Candidate-only petal balance

The local launcher builds an in-memory copy from two pinned inputs:
[the original package](../../data/catalog/catalog.json) and the
[125 explicit native catalog differences](../../data/candidates/cf6185d2-display-deltas.json).
It writes only to the gateway's private disposable staging folder. The
gateway verifies the digest of the package it actually loaded and requires
the behavior table before accepting any guests. Missing, old, or altered
staging input fails startup rather than silently changing the rules. The
file is not available as an HTTP asset. A launcher and binary must be
updated together. No private save is replaced.

The 117 base Damage values on 13 petal types and 8 Shovel reload times
come from the observed client. For example Common Leaf is 16 → 20,
Common Sawblade 40 → 38, and Eternal Shovel 2 → 3 seconds. The runtime
test materializes each changed petal and checks damage on the entity or
reload on its slot. A controlled Common Leaf contact with a zero-armor
Normal target actually moves HP from 10000 to 9980. The original
118-entry catalog and all monster definitions are retained; this patch
does not add an authoritative Fossil or infer the 29 ambiguous fields.
The separate no-stage native fixtures retain the base package as a control.

To check the launcher and native consumer together with Node 22 or newer:

```sh
WORLD_CANDIDATE_MECHANICS_BINARY=/path/to/build/world_cf6185d2_mechanics_test \
  node --test tests/candidate/runtime-catalog.test.mjs tests/candidate/catalog-balance.test.mjs
```
