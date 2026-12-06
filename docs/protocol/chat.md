# Native Local chat: confirmed path and overhead-text investigation

This note is for the frozen 2026-12-04 client, build
`367f7f58cf1d58cdab9c5375804f83d84adb471f`. It does not claim the live
official server still uses the same packet layouts.

- The original submitter `f2028` writes client command 74 as a NUL-terminated
  message, a numeric channel selector, and a NUL-terminated target. The
  private server accepts only Local and delivers it to nearby sessions in
  the same world (see `Session::submit_chat`).
- Server command 46 is already used for the original chat feed:
  NUL-terminated text followed by RGB. It has no speaker entity handle.
  The original `f1969` dispatch includes a separate native notification/feed
  construction path; neither this alone nor putting the speaker's display
  name in the string attaches text to the entity.
- The sparse entity name strings (80 and 81) are not a confirmed
  speech payload; 81 also has identity comparison consumers. Neither is
  reused for chat. Combat number command 99 accepts a handle but renders a
  numeric amount, not a chat string. No authenticated, cross-channel, or
  overhead rendering behavior is inferred from these fields.
- To identify the original overhead path, capture two distinct Local
  messages from the same flower and one from a second nearby flower on the
  current official client. Check the receiving view, capture the visible
  lifetime, and compare the server-to-client records around each send for
  the message and that flower's entity handle. Confirm the decoder and
  renderer before adding any production fields. A screen recording alone
  can confirm layout and lifetime, not the wire field.
