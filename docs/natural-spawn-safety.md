# Natural birth safety

The world rejects a natural mob placement when its birth disc would come
within **200 world units of the edge** of any living, connected flower on
that map. This uses both actual radii, including enlarged bodies and rolled
mob sizes. It is a private gameplay setting, not an official measurement.
Area, point, forced-rarity and naturally promoted spawns all run the check.
Underground worms cannot bypass it, and every newly placed chain segment
uses the same rule. A blocked site is retried within the existing attempt
budget, then deferred until the area's normal cooldown; births never fall
back to a player position.

Existing movement, combat, deliberate admin placements, summons, scripted
combat offspring and map-only props (e.g. the Target Dummy) retain their own
rules. Disconnected actors keep their ordinary body-collision semantics but
not a permanent extra exclusion ring.

Regression: build target `world_spawn_safety_test`, run CTest
`world_spawn_safety`. Also run `world_ecology`, `world_world`,
`world_combat`, and `world_allegiance`.
