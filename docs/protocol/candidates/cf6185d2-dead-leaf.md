# Dead Leaf: additive petal health (isolated candidate)

The b84d281 preview and shared legacy authority apply Dead Leaf's existing
reload penalty but never consume `petal_health_bonus`. An already damaged
Basic petal retained its original max HP after equipping two Dead Leaves.

The isolated pinned cf6185d2 original-client export
(`tools/candidate/native-browser-fixture.mjs`, `onNativeCatalog` petal 114)
reports zero from Common to Legendary, then +15%, +30%, +45%, +60% from
Mythic through Eternal, and +5% reload time for each non-empty tier. It has
no Unique row. All values agree with the checked-in authority catalogue
(with the original float rounding). That export alone does **not** establish
the original server's stacking arithmetic. The adjacent
[companion mechanics description](../../../reference/wiki/en/petals/Dead_Leaf.md)
states that each Dead Leaf adds a fraction of **base** HP and stacks
additively with Petal Health talent. This patch uses precisely that
interpretation; it is not a new claim of live official verification.

Example: a 100-HP base petal, one Ultra (+30%), one Mythic (+15%) and a
+15% talent give 160 HP on this preview, not 166.75. On equip/unequip and
talent changes an existing petal keeps its current HP fraction, not its
absolute HP; this avoids healing by swapping. Rematerialized petals use the
same bonus. Mob summons do not gain petal HP. Dead Leaf's reload penalty is
unchanged; ranks and empty blueprint rows use existing catalogue handling.

Validation: the new native cases reproduced two failures on the b84d281
shared authority. They cover one Ultra plus one Mythic, composition with a
Petal Health talent, and removal down to a zero-bonus Legendary leaf.
