# m28 official-client compatibility acceptance — 2026-12-19 UTC+8

## Actually observed

- Around 04:52 UTC+8, the ordinary [official desktop page](https://florr.io/)
  rendered its native title. The script element pointed to
  [35adb4f](https://static.florr.io/35adb4f26da97ae97769676c24d3f4136108e638/client.js),
  the exact version-pinned assets tested locally. The official menu and
  in-client changelog opened. Choosing Play as guest reached Connecting;
  no official match was observed. The cloud connection result does not
  establish a general outage or a rule about real users' guest accounts.
- The public [Hong Kong m28 entry](https://m28.xn--0iv.gay/) returned 200
  and its public bootstrap identifies **cf6185d2**, not 35adb4f. The
  [legacy entry](https://florr.xn--0iv.gay/) returned 200 separately.
  This is an HTTP/version observation, not evidence both public servers
  completed a match. Neither service was changed.
- [Source upstream](https://github.com/xcx0902/florrio-world/commit/a0abfa70a45b0aff070b3277db6d0ec4998b8ddf)
  stayed at a0abfa70, not the official client's application protocol.

## Release boundary

The target is unmodified in-client play, not just a matching catalog,
an MP3 decoding successfully, or a synthetic first scene. Stock 35adb4f
still lacks a verified same-origin hosted guest/profile/world integration.
That dependency is a release stop. No authentication changes, official
account interactions beyond ordinary guest entry, or deployment formed
part of this acceptance. Do not push the older client or copied database
as if it were a matching live release.

## What the evidence covers

| Area | Verified on an isolated target or from a public build | Still needed |
| --- | --- | --- |
| Portal, combat, respawn, reconnect | [Six-map matrix](m28-native-portal-matrix.md) used actual cf6185d2 controls, including two real wild-population runs at Lv200. | Stock 35adb4f through first match and all target maps; not inferred from two identical map files. |
| Terrain and tilesets | Nine enabled Tiled map sources and two tile-collision sets match the pinned official client. | Crystal Room and Pyramid entrances/roundtrips. Their assets or labels alone do not enable entry. |
| Crystal Shard and both Scarabs | Native pinned catalog numbers; [copied SQLite profile](modern35-storage-copy.md) confirmed distinct 1/10 pickups, restart, concurrency and rollback. | Authoritative in-match mob spawn, damage, loot eligibility and equip/Gallery in stock client. |
| Mysterious Relic | [Candidate engine correction](modern35-relic-healing.md) now shares a received effect between equipped allies; tested with an actual Rose and two or three flowers. | Verify official server radius, group limits, damage/heal split and rounding in a live match. |
| Sound | 257 original MP3 resources decoded with the browser audio stack. The official title settings showed Game, Graphics, Controls and Credits; no Audio tab was visible before entering a match. | Active game event playback, audible mix and per-category persistence on desktop and physical Safari. |
| Rock, Fly, Dust, Claw, Second Chance | Pinned catalog comparison plus candidate engine coverage; Claw/Second Chance independently exercise exact boundaries. | Matching official server damage, especially how hidden shields, critical values and rounding settle. |
| Existing equipment persistence | In touch Chromium with an iPhone-sized viewport, drag-and-drop Fossil/Dust, swap, and restart/leave-reenter preserved the actual worn equipment. | Physical Safari and the newly linked gear/talent feature are separate. |
| Petal preset → talent association | Both pinned changelog files were read, and only the newer file documents association. In cf6185d2, saving equipment originally retried the same Settings field and blocked subsequent talent commands; the candidate now recognizes the extra bounded per-row value without applying a tree. A real O hotkey save followed by a talent switch failed on the baseline and passed on the patched local gateway (including save/restart). Separate slots or a save acknowledgment are not proof of an associated switch. | Two distinct linked loadouts must cause the expected gear and talents both directions, plus reconnect and account isolation. Do not invent a wire field or a separate unlink button. |
| Guild officers / Unique announcements | Official text and changelog are evidence of interfaces and templates only. | Actual invite/removal permissions and native valid named/unnamed announcement trigger. |
| Guest account link | Real official changelog confirms the high-level link prompt and later gate. Private-server open guest policy intentionally differs. | A normal supported guest entrance for the pinned build, without transplanting identity from an older client. |

### Local commands and relevant outcomes

- For the exact pinned pair, run `modern35-audio.browser.test.mjs`,
  `modern35-client.browser.test.mjs` and
  `modern35-cf-boundary.browser.test.mjs` together with the stock asset
  directories, Chromium and the repository-built bootstrap fixture. The
  grouped rerun was **7/7, no skips**; the stock guest rejection is a
  negative control, not a successful 35adb4f match.
- Six compiled baseline engine suites passed on 3693a59, including
  Second Chance, combat, maps and copied storage. The final Relic engine
  patch separately passed its ten paired-healing cases and four
  related combat/Jungle/talent/petal regressions. This is isolated world
  settlement, not native 35adb4f multiplayer.
- The matched offline map/resource/preset evidence tests were **7/7**, no
  skips. A paired preset release claim still requires the native control
  path, not a changelog parser.

### Additional m28 Jungle Dummy touch acceptance

The rebuilt `57ec1a9` candidate was tested with the compatible cf6185d2
client in an iPhone 13 Pro Max-sized Chromium touch viewport (rotated,
pixel ratio 3, scale 1). After a native standalone unequip near an
authored Dummy, the four visible settings changed from `[10,1,0,0]` to
`[32,32,2,1]`: 32 base damage, 32 base armor, Lightning and Armored.
The equipment and Dummy mutation queue drained before success. The
simulator does not establish physical Safari behavior or the complete
desktop walk-to-Dummy route.

The acceptance waits for the server acknowledgement after each full
drag. Its earlier snapshot could capture an intermediate slider value
before the last input was settled. The slower local test build also
gets an explicit, bounded cold-start timeout; the normal gateway
default is unchanged. No game rule or production process was altered.
