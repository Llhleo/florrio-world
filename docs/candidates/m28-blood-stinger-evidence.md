# Blood Stinger #63: m28 migration evidence

The existing public native catalog reader ran before any login action in an offline Chromium context with all WebSockets closed. The SHA256-pinned cf6185d2 and 35adb4f scripts/WASM had the same English display row, id 63 / blood_stinger (short in-game name: Stinger). This is not Blood Sacrifice (#108). In both catalogs:

| Rarity | Self-damage per copy | Native copies |
| --- | ---: | ---: |
| Common | 5 | 1 |
| Unusual | 15 | 1 |
| Rare | 45 | 1 |
| Epic | 135 | 1 |
| Legendary | 405 | 1 |
| Mythic | 405 (inherited tooltip) | 3 |
| Ultra | 420.8883361816406 | 5 |
| Super | 729.0000610351562 | 5 |
| Eternal | 1262.6650390625 | 5 |

The native cooldown is 7500ms; no Unique combat row was present in the direct sample. The runtime's existing sparse-catalog inheritance provides the above values; this patch does not modify any catalog attribute. The [public Blood Stinger article](https://florrio.wiki.gg/zh/wiki/Blood_Stinger) and the English community snapshot in this repo corroborate the trigger on appearance. The English snapshot and [public Sponge article](https://florrio.wiki.gg/wiki/Sponge) describe the nonlethal floor for both immediate and deferred cost. Do not substitute the legacy ID62 display-damage table for the verified ID63 rows.

The local candidate models it as a player-owned queue cost, not an enemy or team-link hit. It uses existing invulnerability/Cotton/Sponge/shield pathways and caps only this cost after settlement before Second Chance. It does not change legacy host combat, drop rates, Mimic copying, save schema, or production. Catalog comparison does not establish the official server's mitigation order, all combinations, or 35adb4f live entry.
