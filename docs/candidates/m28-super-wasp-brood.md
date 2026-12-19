# Super Wasp: individually replenished brood (CF candidate only)

The upstream [Super-shooter calibration](https://github.com/xcx0902/florrio-world/blob/82c04445a1b5fb6e729672f062173c481a08fe2f/docs/protocol/super-shooter-calibration.md)
reports that two identified Ultra Wasp children belonged to one Super Wasp on the
historical b7216fcf client. One died; the mother entered state 3 and produced one
replacement about 0.837 s later. Two live *direct* descendants is a working cap
consistent with that window, not a measured hard server constant everywhere.

Scope: only wild Super Wasp on the m28-compatible rules profile. The intent is a
single birth after a 0.8 s antenna warning, with existing aggro still visible, a
separate cap for each mother and replacement after loss. Ordinary sight-range
loss during the warning does not delay the imminent birth until re-acquisition;
death or invalidation of the current target still cancels the pending birth.
Like the scheduling interval, this is upstream's local policy, not a recovered
official constant. No change to the
legacy default, Hornet, Mecha Wasp, Eternal/Unique extrapolations, allied summons,
or the geography and natural population caps.

This is not the full upstream special-attack update: staged spin, normal versus
special stinger handles, rear fire and recoil still need a separate port and
native-client validation. No new 35-adapter, normal guest entry or public 35
gameplay evidence is supplied. No client overlay or official assets included.

Run the full existing native behaviour target from a configured build:

    cmake --build build/world/native --target world_behavior_test
    ctest --test-dir build/world/native -R '^world_behavior$' --output-on-failure

Verification on d4c0e288 plus this change: the final W4 assertions failed on
the original runtime (7 failures) and passed on the patched runtime. W2 combat
and the CF projection suite also passed. These were the compiled repository C++
test targets (GCC 14, C++20), not live guest sessions. The Wasp fixture makes a
synthetic player damage-immune but targetable, so ordinary Super stingers cannot
end the observation before the first birth. It then checks 16 warning ticks at
50 ms, single birth, self-contained limits for two mothers, a dead child's
replacement, cancellation if the mother dies or her target becomes protected,
on-time completion after ordinary sight-range loss without a duplicate on
re-acquisition, and the legacy profile's five simultaneous births. CF full/delta projection
already serializes mob_state; a browser visual check of vibrating antennae and
35 gameplay are still outstanding.
