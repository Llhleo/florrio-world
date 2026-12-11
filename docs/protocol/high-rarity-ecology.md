# High-rarity natural ecology (2026-12-11)

This changes the **composition** of ordinary hard spawn polygons, not the
number of population slots. It does not change TMJ species weights, spawn
delays, the fixed/point spawners, entity limits, collision checks or HK's
1536 independent heads/map setting. Administrative spawning is not used.

**What the original establishes.** The [live original changelog](https://florr.io/static/i18n/en_US/changelog.txt)
(Jan 5 2024, Oct 14 2025) describes Ultra as much more likely in hard areas
but not categorically restricted to them, and nearby Luck affecting natural
mob rarity. It does not publish current numerical birth rates. The
[community spawner observations](https://official-florrio.fandom.com/wiki/Mob_spawner)
([Nov 24 snapshot](../../reference/wiki/en/mobs/Mob_spawner.md), retrieved Dec 1)
place D45–62.5 in the Mythic-colored band and D65–75 in the Ultra-colored
band. That page links a [developer comment](https://discord.com/channels/668937237010055189/668939882416308274/1449512779273863318)
on the minimap showing the highest rarity with more than a 5% spawn chance.
The [Luck observations](https://official-florrio.fandom.com/wiki/Luck_(attribute))
([same snapshot](../../reference/wiki/en/petals/Luck_(attribute).md)) describe
about 50% Ultra at effective D70 and all Ultra at D80. These are community
observations, not live measured official weights. The ordinary authored
polygons top out at D75; nearby players can push *effective* difficulty above it.
A [September 4 Ant Hell field report](https://www.luogu.com/article/rsobrt8p)
also describes an increase in Mythics deeper into the map, not a uniform
increase throughout. Sightings in a room are not a census of births.

**Local policy.** In eligible polygons at base D42.5+, the ordinary rarity draw
now ends at Ultra, rather than awarding Super directly from the same Gaussian
tail. Special Super promotion is separate. Mythic weight ramps up to 1.5×
between effective D42.5 and D45. This multiplier is a **private tuning choice**,
not an extracted game constant. Ultra remains a possible tail in ordinary
low areas. In eligible high polygons, its share is at most 5% through D62.5,
then interpolates to 50% at D70 and 100% at D80. Remove no catalog rows to
create a higher rarity: forced, maximum and species restrictions win. An
Ultra-only species is not downgraded to manufacture a lower-rarity row. All
other weights retain relative proportions within the remainder, aside from the
specified Mythic bias. Unknown intermediate original odds remain estimates.
This is not a blanket claim that every mythic-or-higher encounter rate should
rise in every polygon: some *Mythic* zones had too many Ultras.

**Measured natural births** on the compiled maps, comparing deployed baseline
`0b6070a` to the **isolated density change** `2f06f94`, before separate
Super policy. Same map/catalog inputs, seeds 1–24, first 50ms simulation step,
no players or administrator, count only non-segment heads with a natural
birth polygon (exclude fixed/point/zero-density spawners and map objects).
Both runs have identical capacities in every sampled polygon; successful
placements may differ because size, occupancy, and RNG paths differ. These
are startup fills, not steady-state counts on a populated server.

| Natural polygon | Band | Heads | Observed change |
|---|---:|---:|---|
| Garden /5/225 | 45 | 1296 | Mythic 257 → 360 |
| Garden /5/227 | 55 | 888 | Mythic 648 → 710 |
| Desert /5/414 | 62.5 | 912 | Mythic 786 → 846; Ultra 87 → 34 |
| Garden /5/229 | 65 | 888 | Ultra 146 → 171 |
| Garden /5/230 | 70 | 1272 | Ultra 550 → 613 |
| Garden /5/231 | 75 | 672 | Ultra 480 → 508 |
| Training Grounds (all ordinary polygons) | ≤0 | 8280 | Mythic/Ultra 0 → 0 |

| Biome | Mythic births in D45–62.5, before → after | Ultra births in D65–75, before → after |
|---|---:|---:|
| Garden | 3768 → 4459 | 1176 → 1292 |
| Desert | 4359 → 4829 | 979 → 1116 |
| Ocean | 9158 → 10470 | 514 → 594 |
| Jungle | 4692 → 5278 | 592 → 666 |
| Sewers | 6814 → 7619 | 5687 → 6400 |
| Ant Hell | 4238 → 4746 | 3507 → 3788 |
| Factory | 5842 → 6551 | 1897 → 2199 |
| Hel | 1987 → 2243 | no authored D65+ polygon |

To reproduce, build `world_core` at each revision. From the checkout containing
this harness, use the headers and archive from the **same** revision under test:

```sh
c++ -O2 -std=c++20 -I"$CHECKOUT/server" tools/verification/spawn-census.cpp \
    "$BUILD/libworld_core.a" -o /tmp/spawn-census
/tmp/spawn-census "$CHECKOUT" > /tmp/census.csv
```

`ctest -R world_ecology` exercises bounded bands, actual nearby-player Luck,
ordinary/forced/capped/zero-density cases, and the existing Garden/Jungle
species/density regressions. Revisit the private interpolation and Mythic bias
if newer measured probabilities become available; do not expand global
population or claim exact live parity based on these counts.
