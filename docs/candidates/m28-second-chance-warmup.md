# Candidate Second Chance enable delay

Evidence: the [public 35adb4f client](https://static.florr.io/35adb4f26da97ae97769676c24d3f4136108e638/client.wasm), WASM SHA-256
4bebcfe64deec65a1920bc1e42aa45f7c3bb971c9f712cf671f9e6496e0084d2,
states that Second Chance must stay enabled for 10 seconds before it can trigger.
This verifies enable timing in the official client notes, not the official
server's rules for changing maps, reconnecting or recovering a saved death.

The private m28 simulation starts the delay when it applies the transition
from no enabled Second Chance to enabled. Equivalent updates, changes of
other talents/gear and upgrades while the ability remains enabled do not
restart it. Re-enabling genuinely starts another delay, without shortening
a longer cooldown from a preceding activation. Time advances on the
authoritative simulation clock, not the browser clock.

This candidate reuses the timed readiness already in its transfer/saved
actor. Same-life rebinds and in-process map transfers keep the interval;
saved actor/death restore uses its committed remaining duration. An older
save with already-enabled talents and no remaining duration is not treated
as a newly enabled talent. Respawn protection is independent. These choices
are explicit local policy, not independent official observations.

No persistence schema, browser/client protocol, gameplay asset, or legacy
default was changed. No deployment was performed.

Run `ctest --test-dir build -R '^world_recording_combat$' --output-on-failure`
with the native target built. The fixture checks one millisecond before and
exactly at the boundary, effective talent toggles, unchanged legacy rules,
ordinary cooldown and same-process rebind/transfer plus cold restore.
