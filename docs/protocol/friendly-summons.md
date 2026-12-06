# Friendly summon size and Stick drift

Checked 2026-12-06 against the frozen official client build
`367f7f58cf1d58cdab9c5375804f83d84adb471f`, current community pages and our
original-client packet audit. The December 4 client petal exports for Stick and
Magic Stick show summon stats and lifetime, not summoned radius or steering
constants. The native radius is read separately from the mob descriptor and
friend flag; the renderer does not shrink friendly mobs on its own.

| Finding | Evidence or confidence |
| --- | --- |
| Ultra friendly Soldier Ant radius 40 and Beetle radius 80 (wild: 160 and 320) | [Ant-Hell wire audit](evidence/ant-hell-radii.json): 12 distinct friendly ant handles and four beetles. |
| Summoned appearance is distinct from equivalent wild mobs | [Beetle (Summoned)](https://florrio.wiki.gg/wiki/Beetle_%28Summoned%29) documents the smaller appearance. The [Stick history](https://florrio.wiki.gg/wiki/Stick) records the 2025-10-29 split into Summon rarity and the 2025-10-30 rarity-label update; card stats should not be used as evidence of wild geometry. |
| Stick storms drift in the direction the flower travels, after roughly one second of sustained travel, not on tiny movement; defense gives a straighter path and attack more deviation | [Chinese community gameplay notes](https://florrio.wiki.gg/zh/wiki/策略/花瓣机制分析), [Stick](https://florrio.wiki.gg/wiki/Stick), and older original gameplay footage [Stick - Florr.io, 2025-06-25](https://www.youtube.com/watch?v=kE9_ooj6WYI) corroborates controllability, but predates the October rework. |
| Allied Sandstorms pass through mobs and still deal contact damage | [Sandstorm (Summoned)](https://florrio.wiki.gg/wiki/Sandstorm_%28Summoned%29); keep wall clipping and damage separate from body push. |

**Local tuning, not recovered original constants:** the physical and display
radius of supported petal summons uses one quarter of the wild radius, capped
at the corresponding Ultra summon radius. This preserves the two verified
Ultra anchors and keeps a Stick storm at or below 60 units, rather than
inheriting the local Eternal wild radius of 630. Wild mob radii are unchanged.
The actual official radius of current Sandstorm summons, other petal summon
tiers, and precise drift coefficients were not recovered.

The server steers storm velocity from the owner's actual movement (excluding
knockback), eases speed when the owner turns or stops, varies the drift by
stance, and limits how far a storm runs ahead. Both Stick variants share this
controller. The recorded petal duration is applied; no UI, wire rarity or
protocol change is needed.
