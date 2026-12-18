# Candidate hostile-missile contact durability

This is a selective port of [upstream a0abfa70](https://github.com/xcx0902/florrio-world/commit/a0abfa70a45b0aff070b3277db6d0ec4998b8ddf),
not evidence of combat settlement on the official live server.

On current m28, only detached, unowned hostile projectiles with native
descriptors 1 (Dandelion), 2 (Hornet), 3 (Scorpion), 6 (Mantis) and 7 (Wasp)
use this rule. Their swept projectile pass owns contact with an ordinary
orbiting petal, flower or friendly summon. A pair queues one hit in each
direction; each uses its HP at the start of that pair. Already destroyed
projectiles cannot execute later contacts. A full basic petal dealing
10 touching a 100-HP, 20-damage missile leaves 80/90 HP, then 62/82 HP on
a second identical contact. Both entities keep the normal damage pipeline.

This does not add a cooldown, new attack pattern, map damage, loot or player
credit for projectile deaths. Existing TTL, mounted interception, launch
HP behavior, account ownership, PvP and spawn protection still apply.
Owned shots and unreviewed descriptors are not upgraded to durable
missiles here. Glass and Lightning keep their separate interceptor
processing rather than gaining a second direct hit.

The world_recording_combat test exercises all five descriptors, both rounds
and event counts, later-target suppression after zero HP, TTL, a high-speed
crossing, mounted missiles, protected/vulnerable flowers and a player's
summons. The world_allegiance and world_behavior tests provide broader
lifecycle and ownership controls. This is not an official-client migration
or deployment.
