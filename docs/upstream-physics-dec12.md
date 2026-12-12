# Upstream gameplay port, December 12

Starting point: private `a51d7ec376ef7ce42022d6e9079f0fed69cc8bca`. Compare the
server hunks of [Desert d80c79c](https://github.com/xcx0902/florrio-world/commit/d80c79cb2253dcbbe1689cceb910aa4b1a99139e),
[attraction / webs 5af027c](https://github.com/xcx0902/florrio-world/commit/5af027c),
[collision f36ec73](https://github.com/xcx0902/florrio-world/commit/f36ec73)
and [Sewers f609dae](https://github.com/xcx0902/florrio-world/commit/f609dae).
These are upstream recording-derived fits, not official game source.

- Desert: finite Fire Ant Burrow swarm (30 births, immunity and swarm credit);
  low/high-rarity Scorpion tail and poisoning, special desert-centipede cycle
  and linked body timing, Beetle pursuit/turning and Nazar's independently
  recharging charges. All natural spawn pools remain unchanged. Use the
  companion catalog changes (Scorpion poison and sizes). A spawn-protected
  flower does not activate a burrow in this fork.
- Petals: coast continuously back to orbit after displacement; acquisition
  radius depends on stance radius plus Lentil; targets can stay acquired for a
  200 ms hold without refreshing every tick, unless they die, cross factions or
  burrow. Light and Bur offensive range bonuses are exported by the behavior
  generator. Existing private stick / magic stick summons retain their smaller
  size cap, inertial movement and lifecycle.
- Orbiting petals now trade at most ten alternating, durability-scaled hits
  per simulation step. Projectiles retain their prior private handling; Glass
  retains its cooldown; rolled Dice and shared segment HP resolve per exchange.
  This also avoids continuing to hit with a broken petal or a dead mob.
- Ordinary hostile spider webs apply a fixed 0.3 speed multiplier. Stacking,
  petal webs and Electric Web continue to follow their distinct rules.
- Bodies already moving apart only resolve overlap. Steering uses the retained
  impact velocity, Rubber supplies an additive kick and Leech attenuation is
  preserved. A small Fly may occupy a legal near-wall position without being
  teleported. Real invalid terrain and crowded private-server recovery still
  receive repair. Friendly-summon collision rules are unchanged.
- Bubble recoil uses one summed impulse integrated on the pop tick, then drag.
  Moon receives its impulse and keeps this fork’s independently defined drift.
  Nine extracted upstream traces are replayed in the native suite.

The follow-up Sewers-petals port covers Sponge's per-hit debt, timed repayment,
release on unequip, and slot counter; last-hit Totem stacks and their independent
expiry; Nazar's three-hit charge depletion / actual reload; Talisman evasion;
Bulb activation and rarity-dependent radius. The damage ledger is runtime-only;
neither this port nor its checks modify saved inventory or the frozen client.
Regression checks distinguish periodic Sponge damage from a new physical hit,
and include Second Chance timing.

This set does not replace the frozen client, its protocol, the private
admin panel, save/TP management, spawn rules, or production binaries. Orbit
inputs, dataset geometry, portal charging, remaining Sewers mechanics and newer
upstream commits are separate integration workstreams.
