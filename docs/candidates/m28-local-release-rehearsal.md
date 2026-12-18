# Disposable m28 upgrade / rollback rehearsal

**Local only; this is not a promotion script or permission to deploy.**
This test executes the existing old protocol host and the CF candidate
gateway on two actual independent IPv4 loopback listeners. Browser visits
and WebSockets are contained to the candidate origin. Every release
directory, database and identity is created for the test; it cannot be
given a live address or a player's store.

## What the rehearsed check does

1. Start the old local host and seed its separate SQLite file with one
   synthetic account. Keep the **same** old-service latency WebSocket
   open. At each checkpoint assert its ping reply, unchanged revision
   and start log, and unchanged legacy binary and database/sidecar
   identities, mtimes and SHA-256.
2. Start the previous private-multiplayer CF binary on another origin
   and state directory. Verify the real local health response, running
   executable path and SHA-256, and the pinned client hint. A synthetic
   browser identity creates a living character and moves in Garden.
3. Supply the previous executable with the new executable's SHA-256 pin,
   then offer the authentic pinned 35 resources to the **CF launcher**.
   Both mismatches are rejected before startup while the previous CF
   process and the old-service socket remain usable. This is a negative
   compatibility check, not a diagnosis of the original 35 login protocol.
4. Pause only the candidate and create a read-only-source SQLite backup.
   Validate its integrity and actor record, then seal it. Load a separate
   deliberately marked copy with the real new binary in the wrong
   mode. Its HTTP 200 is intentionally not accepted: the expected
   private-multiplayer process replies single-guest. The trial's synthetic
   nickname differs and must never leak into the recovered copy.
5. Stop that failed candidate, restore the sealed backup into a **new**
   state directory and restart the previous binary on the same candidate
   origin. Verify the account and its saved, moved living actor in the
   actual browser. Start the new binary with the correct private role and
   another fresh backup copy; its checksum and native character must
   also match. The frozen original candidate database and backup are
   unchanged, and the legacy child was not stopped during either switch.

The resolved-path coexistence guard recognizes the actual
`cf6185d2-preview.sqlite3` name, as well as existing `.sqlite` files,
without allowing links, aliases or subdirectories. The storage test covers
the seeded candidate owner; the separate multiplayer guest roots remain
empty. A release-wide multi-guest backup, TLS/domain change, physical
Safari and an operator-monitored Hong Kong trial are **not** demonstrated
by this local rehearsal.

## Recorded local result

The previous CF gateway was compiled from ca47883, and the upgraded
gateway entry from f600acb against the unchanged linked authority core.
The previous branch's native old-protocol host acted as the independent
legacy service; this is **not** a statement about the currently deployed
Hong Kong binary. In the completed local run the synthetic flower moved
125 units. Restored and upgraded browser positions were about 20.3 and
5.5 units from the reference render, both within the acceptance window,
and backups preserved the exact stored actor bytes before either process
started. One old WebSocket answered all six checkpoint pings and the old
database and sidecar snapshots matched throughout. The run took 65.3 s
and passed with no skips (optimized-build timings are not claimed).

## Repeat on a local development computer

Use trustworthy binaries compiled from the git revisions being rehearsed.
The test uses Linux `/proc` only to verify its own spawned worker, not
to inspect any installed or production service.

```sh
WORLD_DUAL_LEGACY_BINARY=/path/to/old/world_host \
WORLD_STAGING_PREVIOUS_BINARY=/path/to/previous/world_cf6185d2_local_gateway \
WORLD_CANDIDATE_GATEWAY_BINARY=/path/to/new/world_cf6185d2_local_gateway \
WORLD_CANDIDATE_ASSETS=/path/to/cf6185d2 WORLD_MODERN35_ASSETS=/path/to/35adb4f \
WORLD_BROWSER=/path/to/chromium \
node --test tests/candidate/staging-rollback.browser.test.mjs
```

Nothing here permits a production bind. Both the coexistence planner and
CF health explicitly retain the release stop. The real 35 client still
requires a normal supported same-build guest/profile/world pair and
authorization for the intended host. No official login/contact,
Hong Kong service, actual account storage or legacy cutover was touched.
