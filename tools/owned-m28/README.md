# Owned m28 World lab
This is an independent, **loopback-only** playtest on a documented new protocol
`m28-owned-v1`. It does not use or emulate the official JS/Wasm, use anyone's
official account, load the m28 live database, or replace the native client.
The maps, authored portal charge, controls, collisions, NPCs, petals, health and simulation ticks
come from the project's existing C++ authority. Canvas and original sprites
are written for this lab; no external assets are distributed or fetched.
Each scratch guest is assigned a temporary room cookie and can reconnect
within the short room timeout. All progress is ephemeral.

```sh
cmake -S tools/owned-m28 -B build/owned-m28 -DCMAKE_BUILD_TYPE=Release
cmake --build build/owned-m28 --parallel 4
node tools/owned-m28/serve.mjs build/owned-m28/m28_owned_authority
```

Open the printed 127.0.0.1 URL in a desktop browser; click 访客进入.
Use WASD or arrows to move and Space to reach outward with petals. Touch has
a drag pad and a reach button. Open a second isolated browser context (or
private browsing profile) to test another guest. There is no public bind,
no existing-game route, and no persistent account. A port can be supplied as
the second CLI argument; omit it for a temporary local port.

Run `WORLD_OWNED_M28_BINARY=... WORLD_BROWSER=... node --test tests/candidate/owned-m28.test.mjs`.
The C++ worker consumes a loopback supervisor's bounded internal text commands
and provides capped JSON snapshots; HTTP v1 accepts only same-origin JSON
controls authenticated by its own temporary cookie. Authority stops movement
after stale input. The host does not publish any third-party assets or commit
to any official client handshake. The 35adb4f official native integration is
still blocked before profile.

## Authored route proof
Movement into a real portal begins the simulation's one-second charge. Leave
the trigger to cancel it. Arrival is allocated by the existing WorldRouter,
not by the browser. The HTTP protocol accepts no map target, direct position
or teleport request; snapshots contain only the authoritative map of the
requesting synthetic guest. The canvas shows projected entrance markers and
per-map colors, not the original art or an abstract fake map selector.

The command-line `--verify-authored-routes` option stages a synthetic guest
just **outside** each authored entrance for faster testing, then controls it
through the actual collision geometry and at least one second of charge.
It checks Garden → Desert → Garden → Ocean → Jungle → Garden,
out-and-back Sewers / Ant Hell / Factory, with a
second alive Garden guest unaffected. A separate no-ecology physics scene
uses the dimensions of one authored Garden wall to verify collision without
mob contact or knockback. It does not claim a handheld
start-to-portal expedition or that every map has full ecology/visual parity.
There is no direct authored Desert → Ocean gate. Enabled Hell (Hel) and the
training area have no tested ordinary portal route here; nested worlds and
Rift modes remain outside coverage.

This lab does not implement the new catalog entities yet, new sounds/settings,
menus/loadouts, persistent progress, full combat parity or physical iPhone
Safari acceptance. The host is not a production transport and should not be
exposed as one. The official client's profile handshake remains unimplemented.
