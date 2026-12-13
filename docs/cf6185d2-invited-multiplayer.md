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

## Public multiplayer (new service only)

Set `FLORR_PUBLIC_MULTIPLAYER=1` **only** on the new service, before
starting the launcher or paired gateway/edge wrapper. Pass the existing
separate owner and guest directories, exact HTTPS origin and
`--private-https-startup` (or `privateHttpsStartup:true` on the worker).
For an embedded wrapper, set `multiplayer:true` on the edge. Both launchers
read the environment setting; alternatively pass `publicAccess:true` to
both functions. Keep the deployed font routes, viewport adapter and
canonical Host/Origin mapping. Never publish the loopback worker directly.

- Omit `--access-code-file` in this mode. The public edge first checks
  the worker's local health response for `publicMultiplayer:true`. It serves
  the native canvas directly, never issues or trusts invitation cookies,
  and excludes login, admin and health endpoints. Guest identity still
  uses the game's existing same-origin storage, separate on IP and DNS
  origins. A new browser never receives the owner's slot or capabilities.
- Public play has no configured simultaneous-player or lifetime guest-count
  cap. It does not imply unlimited CPU, RAM, disk, or file descriptors.
  The administrator may pause new admissions without evicting live players.
  HTTP, pending-socket, frame, rate, idle and write-queue protections still
  apply. New guest creation alone has 64 burst credits and recovers one
  every two seconds; the worker retains 512 MiB of free disk. Existing
  guest tokens do not consume registration credits. At most 16 disconnected
  accounts remain warm; evicted guests re-open their durable SQLite files.
- Keep private backups of both stores and the deployed runtime. To restore
  invitation policy, unset the environment flag, supply a valid private code
  file and restart this updated pair. All existing slots remain readable,
  even if there are now more than 128. Do not revert to a pre-public worker
  with more than 128 guest directories; that version refuses to start.

Run `node --test --test-concurrency=1 tests/candidate/{private-beta,public-multiplayer,native-multiplayer.browser}.test.mjs`
with the verified `WORLD_CANDIDATE_ASSETS`, `WORLD_CANDIDATE_GATEWAY_BINARY`
and `WORLD_BROWSER` paths, Node 22.13+ and no global public-mode flag.
The browser tests route every test hostname to loopback. Concurrent
protocol admissions are not a benchmark of full-world combat capacity.
