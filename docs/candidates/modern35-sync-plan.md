# Reproducing the 35adb4f → m28 sync checklist

The [portable manifest](../../data/candidates/modern35-sync.json) is an
allowlisted display contract and twelve item release checklist, not a runtime
game catalog. It gives the client and server one target for Crystal Shard and
the two Scarabs, labels the official evidence available for each change,
and keeps untested official spawn, AI, damage and drop behavior unasserted.
No client images, sound, strings, recordings, assets or captures ship with it.

The verifier independently checks both JS/WASM pairs, parses bounded static
resource records without running game code, compares bytes, and confirms the
presence of the ten audio control labels in all seven localizations. It only
prints counts and the project-authored plan. MP3 headers verify file type, not
runtime playback or output device behavior. All 257 embedded sound files decoded into non-silent PCM in the
[full browser decoder check](modern35-stock-recheck-2026-12-18.md). This was
an independent decoder, not proof the game itself played them.

A separate stock-browser test now clicks Play as guest, waits for the
Connecting screen, and operates its native settings in a local-only fresh
guest fixture. The Settings panel paints Game, Graphics, Controls and
Credits, not Audio. Controls and Credits each open with their own contents.
These actions caused no real-time Web Audio decodes, graph connections,
buffer-source starts or media playback calls. This pinned pre-world path
should **not** be used to declare an audio bug, add a fake menu, or certify
events audible in a joined game. In-world sound triggers, category settings,
persistence and physical-device output remain open acceptance items.

The browser test checks the three small, named catalog entries against the
**actual stock client** exports, and rejects a modified Scarab drop count.
Neither check replaces a real post-greeting profile and world roundtrip. The
existing CF launcher/routing and both deployments remain untouched; the audit
always reports `canActivate: false`.

Run from the repository root after installing the existing test dependency:

```sh
node tools/candidate/modern35-sync.mjs /path/to/35adb4f /path/to/cf6185d2
WORLD_MODERN35_ASSETS=/path/to/35adb4f WORLD_CANDIDATE_ASSETS=/path/to/cf6185d2 \
WORLD_BROWSER=/path/to/chromium node --test --test-concurrency=1 \
  tests/candidate/modern35-sync.test.mjs tests/candidate/modern35-client.browser.test.mjs \
  tests/candidate/modern35-audio.browser.test.mjs
```

### Verify terrain against both browser builds

```sh
node tools/candidate/modern35-sync.mjs /path/to/35adb4f /path/to/cf6185d2 --maps
```

This reads the pinned clients' actual embedded map and tileset bytes rather
than inferring compatibility from the count of unchanged maps. The nine
enabled authoritative map sources match as Tiled JSON, and their compiled
server files pass the existing digest checks. The two tilesets match in
geometry; only a tile's image path is ignored when comparing against the
authoritative source. The candidate index has 21 validated static transfers;
this is not a test of the stock client's wire route, zone availability, or a
player walking through all 21 portals.

Crystal Room artwork is present and unchanged but its candidate entry is
still disabled. Neither Pyramid layout is implemented. This check must not
enable those maps, assign values on the network, or approve deployment.
