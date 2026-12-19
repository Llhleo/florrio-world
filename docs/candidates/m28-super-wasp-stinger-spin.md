# Wild Super Wasp stinger spin (m28 CF candidate)

Only the opt-in candidate's wild Super Wasp changes. Brood behavior, ordinary
Wasp firing, other ranks, allied Wasps, Hel/Mecha variants, and the legacy
game are unchanged. No claim is made about the current official 35 service.

The [historical upstream Super-Wasp calibration](https://github.com/xcx0902/florrio-world/blob/82c04445a1b5fb6e729672f062173c481a08fe2f/docs/protocol/super-shooter-calibration.md)
records three stinger warnings of 2.0034–2.0164 s and a subsequent +3 rad/s
sweep. The original type-7 Ultra projectile (radius 88) briefly mounts at
(-260, 0), separate from the ordinary radius-143 Super tail, then continues
on the same object ID. Its curve begins on the mount tick using the Ultra
body scale, 300/240 rad/s, rather than the Super mother's 300/390. The
candidate retains the existing native objects, first-flight integration, and
mother attachment fields, without any additional client interface.

The candidate replaces the fixed-circle burst for this single species/rank
with the shared two-second warning and five-second sweep, a bounded release
and successor per simulation tick, and the historical lower-rank curve.
The recoil range and cooldown are the bounded local reconstruction inherited
from the Hornet patch, not exact Wasp measurements. Brood and spin warnings
cannot overlap. An invalid target or removed mother clears an unfired
stinger; living targets merely moving out of sight do not stop the
active sweep, and existing flights finish normally. The historical type-7 sample clears
its attachment but retains a separate shooter-owner field after release.
This candidate clears both temporary viewer links on detach, as for the
Hornet, before the ordinary world-space move. This prevents a stale owner
handle when the mother leaves a viewer's scene. The historical owner field
is therefore not reproduced on an airborne Wasp shot; no equivalence of
the full snapshot or warning pixels is claimed.
