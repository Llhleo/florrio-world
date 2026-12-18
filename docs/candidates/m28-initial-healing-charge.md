# m28 continuous-healing first charge

[Upstream 10ca1ac combat notes](https://github.com/xcx0902/florrio-world/blob/10ca1ac6d2537a26b39d174391cd1a2bd6e8ea7e/docs/combat.md#L35)
and [its authority implementation](https://github.com/xcx0902/florrio-world/blob/10ca1ac6d2537a26b39d174391cd1a2bd6e8ea7e/server/world/world_instance.cpp)
describe a complete first recharge at fresh entry, map transfer, and talent
reconfiguration. Once enabled, the equipped continuous aura survives an
ordinary combat break. Its required conditions still apply. This is upstream
implementation evidence, not a newly observed 35adb4f live server rule.

The existing m28-only readiness flag already gates loadout swaps and
suppression. A baseline authority test on fb3e918 demonstrated that a Leaf
equipped at initial Ready bypassed that gate. Extend the existing flag to
close the fresh-actor, map-transfer and committed talent-change paths for
Leaf, Yucca and Starfish only. Do not copy upstream's broader reset of other
equipment or summons. Ordinary combat break, short reconnect on the same
life, protection duration, non-healing petals, and the default-off legacy
branch retain their existing transitions. No production changes are made.

The authority regression uses actual catalog equipment, committed loadout and
talent operations, input defense flags, a normal depleted-petal reload,
and the actor transfer API between the authored Garden and Desert resources.
It checks no healing until the full charge has elapsed, one real healing tick
after readiness, defense-only Yucca, 75% / above / just below Starfish, and
single sharing to a different Relic wearer with no unrelated recipient or
advance healing. Injury and petal depletion are controlled local test setup;
all restoration, timing, and sharing are settled by the game simulation.

```sh
cmake --build build/world/native --target world_m28_healing_lifecycle_test world_petal_recording_test world_allegiance_test
ctest --test-dir build/world/native -R '^(world_m28_healing_lifecycle|world_petal_recording|world_allegiance)$' --output-on-failure
```
