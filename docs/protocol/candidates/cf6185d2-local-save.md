# Candidate local preview save and process restart

The inspected cf6185d2 preview can now use a **separate private save
directory**. This is an opt-in single-guest, loopback-only mode. It opens
no public route, leaves the legacy server, database and schema untouched,
and does not change the release gate.

## What is recorded

- The first empty guest greeting creates a random 256-bit credential
  in the candidate-specific namespace. The original client stores it
  in its own local browser origin. The save contains only its SHA-256
  digest; the guest public ID and cosmetic name are separate. The
  candidate admin bearer is unrelated and cannot authenticate as a guest.
- The server serializes its existing WorldInstance transfer snapshot into
  a marked SQLite schema: compatible map and source fingerprint, safe
  position, health, maximum health, level, mana, talents, loadout and
  checkpoint. Health/progression fields are from the authoritative world,
  not wire values supplied by the browser. Ephemeral connection/entity/life
  identifiers are not persisted or restored.
- SQLite commits on first Ready, an observed map change, a changed state
  at 250 ms intervals, and disconnect. The preview rejects absent,
  malformed and unknown credentials before any profile is emitted.
- On next Ready, the existing router selects the saved map, checks its
  fingerprint and geometry, and uses WorldInstance::accept_transfer to
  materialize a fresh process-local actor with the restored state. A saved
  location or equipped rarity that no longer validates is a hard failure,
  not an unannounced reset to Garden. A separately opened, unrelated
  database is refused before SQLite can migrate or write it.

This is not a new live save service. The proof covers a living actor after
recently committed movement, not power loss before commit, dead-state,
party state, active combat/effects, full inventory/economy, Fossil or
migration of production accounts. The browser same-origin credential is
required; another port or host does not carry it across. Losing that token
does not silently reset the existing guest's directory.

Native bootstrap observation: the client sometimes queues discovery and
metadata before seeing the profile, then sends the complete sequence
`1=83, 2=10, 3=30`. The session accepts that exact bounded, parsed
ordering and waits for tick-1 receipt before lobby tick 2. The earlier
`1=30`, then `2=83` flow remains accepted. An incomplete or unknown
batch is not acknowledged by the alternate path.

## Rehearse

Use the hash-verified local candidate assets and a fresh private directory
(mode 0700). Keep it outside ordinary assets and old world files. Existing
directories with unrelated entries, symlinks or unsafe permissions are
rejected. With the preview stopped, back up that separate directory if
needed; no existing production directory should be given to this launcher.

    cmake -S . -B build/world/native -DWORLD_ENABLE_CF6185D2_LOCAL_GATEWAY=ON
    cmake --build build/world/native --target world_cf6185d2_local_gateway world_cf6185d2_local_save_test
    ctest --test-dir build/world/native -R '^world_cf6185d2_local_save$' --output-on-failure
    preview_save="$(mktemp -d)"
    node tools/candidate/local-gateway.mjs --assets /path/to/cf6185d2 \
      --binary build/world/native/world_cf6185d2_local_gateway --save-dir "$preview_save"

The browser regression uses a new disposable profile and scratch state.
It checks actual native Ready and movement, waits past the disk commit
cadence, abruptly kills the tracked local gateway, and verifies that a
new process on the **same** loopback origin resumes near the saved world
position (not the initial spawn), with stable browser identity. The native
round trip separately checks the exact pre-input saved coordinate. On the restarted process it
separately rejects an empty hello, the old hardcoded fixture identity
and a wrong well-formed random-token namespace with zero profile frames.

    export WORLD_CANDIDATE_ASSETS=/path/to/cf6185d2
    export WORLD_BROWSER=/path/to/chromium
    export WORLD_CANDIDATE_GATEWAY_BINARY="$PWD/build/world/native/world_cf6185d2_local_gateway"
    node --test tests/candidate/local-gateway.test.mjs
