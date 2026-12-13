# CF6185d2 invited multiplayer

This candidate extends the native client's guest play. The old service, its
credentials and its save store are not involved.

- This is opt-in. Retain the private HTTPS edge and invitation code. Pass
  `--guest-dir` to the private-beta launcher (or
  `guestDirectory` and `multiplayer:true` in the split gateway/edge wrapper).
  The guest directory is an empty, separate owner-only directory on first
  use, never a child of the owner save directory. It allows up to 128
  additional registered guests; at most eight simultaneous game sockets.
- Reuse the current owner save directory unchanged. Extra guests have
  independent versioned SQLite files; the guest identity already issued to
  the owner still selects the same owner account. The original browser
  origin matters; do not clear site data or copy guest tokens.
- Each invited browser gets an independent, expiring admission cookie.
  The shared simulation publishes nearby players and their petals, uses
  the normal map transitions and combat, and keeps life-owned loot private.
- Chat uses the native feed: enter plain text for nearby players, or prefix
  `!map ` for the current map. It is not saved. No cross-map chat, squads,
  guilds, or private messages in this candidate. Native protocol command 26
  is used only with the verified CF6185d2 client.
- Rollout test: use two fresh independent test browser profiles and a disposable
  test store behind HTTPS. Check they can play together, receive both Chinese
  and English chat, rejoin after the process restarts, and cannot see the
  management endpoint. Check that the two-section panel identifies the new
  limit and still independently pauses only new sessions. Profile and CPU
  load for more than two clients before announcing capacity.
- Back up the existing new-server database and the paired runtime before
  enabling multiplayer in production. If rolling back, preserve but do not
  pass the guest directory to the unmodified runtime. Never restart the
  legacy service or point it at any preview database.
