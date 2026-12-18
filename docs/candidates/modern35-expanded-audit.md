# Expanded m28 update audit, 2026-12-18

This is a compatibility report, not an official-server match result or deployment.

## Official public client 35adb4f vs cf6185d2

- Full contiguous interpreted resource table: 272 → 529 records; 257 additions, zero removals, 68 changed existing (67 localization and svgo.mjs), 204 unchanged. The narrower initial i18n-anchored scan missed everything before that anchor, including the entire new audio block.
- The 257 additions are embedded MP3 resources (896,884 bytes combined), not just references. Six representative samples (click, Bubble burst, death, chat, boss spawn and successful crafting) decoded to non-silent PCM; in-match triggers and physical iPhone playback were not tested. Ten grouped sound settings appear in the newer UI text.
- The 29 map files, 138 SVGs and routing map data matched. This does not rule out dynamically generated maps or changed server-side availability. Crystal Room map data was already present.
- Native catalog: 120 petals, 75 mobs, 96 unchanged talent rows. New Crystal Shard and two Scarabs, Rock and Fly display changes, and explicit counts on existing loot entries are detailed in modern35-client-boundary.md. Relic help now describes sharing both received healing and damage; no official server formula was reproduced.
- The embedded English changelog confirms loadout linking, guild officer actions and a ten-second Second Chance activation requirement as Dec 7 entries, and body-shaped mob collision as a Dec 6 entry. These are not all newly introduced by 35adb4f or necessarily missing from m28. Web guest account-linking policy should not override the private server's public guest-entry decision.
- The original client starts on desktop and phone-size Chromium, but its greeting version pair differs; m28 correctly does not accept it. No live map play was confirmed. Preserve current production client and five-second protection while developing and testing the new isolated profile, world snapshots and gameplay.

## GitHub upstream, separate from official behavior

- Head a0abfa70 is one code update after 16a9e7a (missile health), and diverges from b12a6b6 (50 ahead / 2 behind with merge base 84dc335). Do not merge wholesale or import database artifacts.
- Local cap/replay: m28 already retains damaged player Missile health; five hostile projectile types with 100 HP touching a 10-damage Basic disappear early, and pre-damaged Hornet windup shots restore HP on release (62.5→125 and 312.5→625). These gaps are not fixed in this branch, and not measured on the official server.
- Pyramid, NPC trading/crafting, reconnect/death loot ownership, and server load changes are separate candidates. Keep existing save compatibility and rehearse migration/rollback before considering NPC changes. Do not assume upstream’s 900s natural-Super cooldown or 10× Eternal/Unique rolls are official.
- Already tested in this branch: max-health ratio after loadout changes, Leaf/Yucca/Starfish recharge gates, and per-attacker numeric Dummy damage. No production changes.

## Additional offline checks

- All seven supported locales carry the ten grouped sound labels. No actual audio start was observed from the guest button in the isolated harness; successful sampled decoding is not event-playback evidence.
- The original client drop-rate function was called across 21 existing catalog base rates × 9 mob ranks × 9 drop ranks. All 1,701 numerical results matched. This does not establish server drop eligibility or quantity. The Assembler preview returned placeholders, which cannot prove crafting recipes are unchanged.
