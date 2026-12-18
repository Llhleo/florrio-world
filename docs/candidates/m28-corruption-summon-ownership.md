# CF Corruption and summon ownership regression

Baseline: 1f7d21b810420f06833ce85a50bc38598aecae5d. This is a local
candidate-authority and native CF snapshot regression, not a browser render
or official 35adb4f game session. No live service or player data was touched.

Two simulated players actually join the same authored Garden or Hel. Their
equipped Ultra Beetle Eggs create the real summons when the fixture stages
the eggs' final HP; it does not fabricate summons or damage events.
The fixture controls contact placement and ensures nonlethal HP when
counting reciprocal hits. Damage itself comes from the equipped petal's
normal candidate rules. Both distinct native viewer snapshots retain both
summons' separate handles and publish each authorized hit only once:

| Scenario | Actual summon-to-summon hits in each direction |
| --- | --- |
| Ordinary Garden co-op | 0 |
| Corrupted Garden flower vs. level 19 | 0 |
| Corrupted Garden flower vs. level 20 | 1 |
| Hel PvPvE, neither wearer needs to equip Corruption | 1 |

The genuine Garden variant changes the corrupted wearer's hatch to a Hel
Beetle; both Hel eggs hatch as Hel Beetles in the candidate. Tested hatch
display and collision radii agree at 80. Each owned summon and its own
flower remain immune to one another. Taking the egg off removes only that
owner's summon with exactly one deletion in each viewer's stream.

## Actual Crown regression fixed

The Crown catalogue records one Mythic Mummy at its activation and six
seconds' duration. The candidate had those timers, but its spawned Mummy
recorded the current player and life without attaching to the worn Crown
slot. It remained physically alive and visible to both native projections
after the wearer unequipped. The red test confirms this even when the other
player's Crown and summon remain active and both summons lie inside both
viewers' interest.

Candidate Crown activation now records the worn-source slot and registers
the actual Mummy in that slot's summon list. Removing/suppressing the source
uses the common cleanup path. The test requires both viewers' deletion
records, leaves the other player's Mummy alone, and keeps the old ruleset's
natural timeout as a separate control. The change neither adjusts the Mummy
damage, cap, live duration or spawn cadence, nor changes the existing
private Corruption stock-return and death rules.

```sh
ctest --test-dir /path/to/build -R '^(world_cf6185d2_interest|world_allegiance)$' --output-on-failure
/path/to/build/world_cf6185d2_interest_test /path/to/source --summon-lifecycle
```
