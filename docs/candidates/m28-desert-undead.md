# Mummy and Pharaoh: fatal-hit phase on the m28 candidate

Wild Mummy Beetles already exist outside the Pyramid (in Desert). Previously
a lethal hit removed them immediately; the authority had an unused Undead
deadline check in the death handler, but nothing started that timer. Under the
candidate rules, a fatal hit now leaves a wild Mummy or Pharaoh at no more than
one HP, projects the native Undead bits, and defers its one normal defeat/reward
until the existing catalog's rarity-specific duration expires. Further hits
do not restart the timer; they may apply status/knockback and earn contribution
but do not heal a Fang wielder from HP the victim never lost. Healing cannot
cancel the phase. Timing uses the world clock, not client input.

**Evidence boundary:** the
[upstream Pyramid measurements](https://github.com/xcx0902/florrio-world/blob/a0abfa70a45b0aff070b3277db6d0ec4998b8ddf/docs/protocol/pyramid-mobs.md)
use a recorded older official build. Common through Ultra Mummy timing is
observed there; higher tiers and Pharaoh use published catalog durations
without a fatal Pharaoh recording. Do not infer exact current-official parity.
The legacy rules, summoned beetles, friendly Crown mechanics, Pyramid entrance,
procedural dungeon, saves and production are untouched.

**Acceptance:** world_recording_combat exercises a real petal contact,
repeated poison ticks, a single durable defeat and legacy/control cases.
The opt-in native portal suite also has a Desert case that crosses the real
authored entrance with a simulated guest. A wounded Common Mummy is staged
at six of seventy HP within attack reach; a native click delivers the last
hit. It checks one HP on authority and in the compatible client's native
health component, and checks the handle disappears after the timed death.
It is not a natural-spawn probability, arbitrary dungeon, 35adb4f, or
physical mobile-device test.
