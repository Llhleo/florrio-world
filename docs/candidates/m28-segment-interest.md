# m28 native segment interest: distance-based AI audit

This change selects a compact visited-slot set only for the CF-native m28
nearby actor publication. The two-argument world-interest method used by the
old server still selects the original full-ID tree. No simulation timing,
targeting, contacts, spawns, balance, or portal behavior changes. A slot is
marked only after its current entity generation has been resolved by
EntityStore. Slots outside the normal 8192-entity budget fall back to the
full-ID tree. Final stable ordering and deduplication are unchanged.

## Why whole-mob distance throttling is not enabled

[Upstream PR #9](https://github.com/xcx0902/florrio-world/pull/9) combines
distant AI time into batches. On this fork's exact 1a10926 baseline, the
existing router batches unoccupied maps, but occupied maps still step all mobs
normally. A local experimental adaptation of the upstream occupied-map policy
was faster in the same authored 250% replay (mean ms, two runs per arm):
Garden/1 19.87→14.48, Garden/12 24.95→14.43, Jungle/12 19.82→14.88.
These are local timings, not Hong Kong load or official-server measurements.
The changed timing also changed the attained natural population slightly.

The speedup did not meet the behavior requirement. At 50 ms per world step, a
scorpion approaching the live player on a formerly distant tick moved
2.479→55.671 units despite acquiring a target immediately in both runs. An
already-aggressive scorpion kept its target for the ten measured out-of-range
steps in both arms. An unobserved Desert Centipede head's first bury/surface
ticks shifted 145/205→151/215; its largest observed movement over one step
changed 25.514→216.757, even with follower updates kept full-rate. Both arms
passed real Garden→Sewers charge, cancellation, reentry and protected arrival.
No occupied-map mob timing change is included.

## Smaller change included

The hot path is reference closure for linked actors near the viewer. In a
local desert crowd of 48 actual Centipede chains and 48 query centers, the
256-bit SHA of returned actor IDs, generations and parent links was identical
for the old and compact paths. The same optimized binary, with three
interleaved runs per mode, gave median p50 92.287→70.320 µs per crowded query
(-24%); mean of the three run means was 105.51→80.60 µs. This isolates
interest lookup cost rather than claiming a whole-server tick reduction. The native projection test compares
complete packets across an offscreen chain head, a moved viewer, and a removed
and replaced chain. Existing disabled/offscreen filters and handle semantics
remain in the original projection.
