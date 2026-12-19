# Wild Super Hornet stinger spin (m28 CF candidate)

Scope: the opt-in candidate's **wild Super Hornet only**. The legacy
three-volley behavior, other Hornet ranks, Wasp/Mecha Wasp, and all Hornet
ordinary missiles and offspring rules outside the special are unchanged.
This is not evidence of current official 35 gameplay.

The [upstream historical calibration](https://github.com/xcx0902/florrio-world/blob/82c04445a1b5fb6e729672f062173c481a08fe2f/docs/protocol/super-shooter-calibration.md)
reported a two-second Hornet tail vibration, an independent ordinary Super
stinger of radius 143, and a lower-rarity special stinger of radius 88 at
`(-260, 0)` on a Super Hornet of radius 390. Its first release reuses the
mounted handle and places it behind the previous-frame centre by
`1.2 * 390 + 88 = 556`; subsequent flight matches the established
`2000 -> 600` speed with `.992/ms` retention. The chosen 400–480 rear-shot
recoil range brackets historical Hornet fits. Neither the game's random-draw
law nor the exact time between specials was recovered.

The candidate holds aim through a two-second warning on its ordinary attached
tail (mob state bit 4 in the existing native field). In the active phase it
steps the facing by +3 rad/s for approximately five seconds, removes the old
forced orbit, and lets the existing inertia from each rearward shot move the
Hornet. The detailed +3 rad/s fit is clearest in the related historical Wasp
samples; applying the measured spin model to the Hornet is bounded local
calibration. A new independently mounted Ultra stinger appears at the first
active tick; from the next tick onward it releases on the same handle and at
most one successor appears. The final tick releases the last attachment
without queuing another. Already airborne shots are not removed if the Hornet
dies or its current target becomes invalid; an unfired shot is removed.
Starting waits for an ordinary tail, no open shot and the end of shot
recovery. Cooldown 10–15 s and a uniform recoil draw are local scheduling
choices, not claims about the official server.

Re-run from a configured native build: `ctest --test-dir build/world/native
-R '^(world_behavior|world_combat|world_cf6185d2_projection)$'
--output-on-failure`. No client overlays or official assets are included.
