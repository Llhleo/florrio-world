# Ocean Starfish: healing and visual state

The 15 December [upstream calibration](https://github.com/xcx0902/florrio-world/blob/6c35fd5981b78c0576810dca22114ecb0424c340/docs/protocol/starfish-calibration.md) measures two untreated recovery windows in Ocean-2. Mythic and Legendary observed slopes were 0.333653 and 0.333230 maximum HP per simulation second. The same analysis describes defensive recovery continuing after target loss and ending, in the same world update, at full HP. These are measurements reported by upstream against an earlier official build; they do not establish the exact live December 19 server formula.

The m28 candidate approximates that measured rate by one third instead of the legacy 40%. Healing reduction is still applied once by the existing settlement path. Reaching full HP clears the native defensive bit before the world snapshot, even if the target died. The petal named Starfish, its HP-based effect, mob contact geometry, client drawing, saves, and legacy defaults do not change. No movement/spin change or network deployment is part of this patch.

The native Ocean/Jungle behavior suite steps the same world engine used by the candidate. It checks both rulesets, target loss during active regeneration, full-health snapshot on the boundary tick, and partial/complete healing reduction. Run the project's `world_ocean_jungle_behavior` CTest.
