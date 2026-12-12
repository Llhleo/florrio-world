# Frozen native chat on the private server

This note is for the frozen 2026-12-04 client, build
`367f7f58cf1d58cdab9c5375804f83d84adb471f`. It does not claim the live
official server still uses the same packet layouts.

- The original submitter `f2028` writes client command 74 as a NUL-terminated
  message, a numeric channel selector, and a NUL-terminated target. The
  private server routes Local to nearby active players in the same world.
  Three separate synthetic guests verified the original `/w #ID text` input
  emits this same command with selector 3. The native `/print-players`
  command instead uses 56 with one C string. The directory returns nearby
  public numeric IDs, never account or connection tokens.
- Server command 46 is already used for the original chat feed:
  NUL-terminated text followed by RGB. It has no speaker entity handle.
  The original `f1969` dispatch includes a separate native notification/feed
  construction path; neither this alone nor putting the speaker's display
  name in the string attaches text to the entity.
- Each newly online player receives one private native line, for example
  `当前在线：2 人｜你的 ID：#17`. The count uses the same logical in-game
  players across all maps as the admin performance panel (including self,
  excluding spectators on the title screen, stale documents and socket pools).
  Only the joining player's public numeric ID is included. A full disconnect
  followed by resume gets a fresh count; transfer, death/Continue, and a pooled
  socket taking over the live connection do not generate another line.
- The sparse entity name strings (80 and 81) are not a confirmed
  speech payload; 81 also has identity comparison consumers. Neither is
  reused for chat. Combat number command 99 accepts a handle but renders a
  numeric amount, not a chat string. No authenticated, cross-channel, or
  overhead rendering behavior is inferred from these fields.
- Same-world guests can whisper by public `#ID` or unique permanent nickname.
  The output uses ordinary feed notices, not an unverified typed-chat command.
  Use `!r message` to reply (notice 46 does not set native reply state) and
  `!map message` for a same-world broadcast. Local, Map and whispers exclude
  the home screen and disconnected players; Map skips the Local distance
  check. Neither a recipient in another world nor a rejected target is
  identified by a private reply. These are private-server compatibility rules,
  not a claim about the official server.
- Upstream `b0230db`/`6a54ad5` target build 52618cae. Do **not** copy
  their command 51 (here it is Passkey get), squad/guild entity components,
  head bubble, or account migrations into 367f7f58. Native squad/guild menus,
  invites, shared rewards, saved membership and Global chat are not provided
  by this port. Native rosters/commands and settings need independent
  old-client reader/writer/renderer validation or a coordinated client upgrade.
- `W1-private-chat` drives three independent frozen browsers; native world
  tests also cover cross-map, opt-out and bearer-token isolation.
- To identify the original overhead path, capture two distinct Local
  messages from the same flower and one from a second nearby flower on the
  current official client. Check the receiving view, capture the visible
  lifetime, and compare the server-to-client records around each send for
  the message and that flower's entity handle. Confirm the decoder and
  renderer before adding any production fields. A screen recording alone
  can confirm layout and lifetime, not the wire field.
