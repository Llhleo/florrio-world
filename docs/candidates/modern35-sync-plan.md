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
runtime playback or output device behavior. Six representative audio files
were independently decoded in the [expanded audit](modern35-expanded-audit.md);
the playable audio and settings tests remain prerequisites.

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
  tests/candidate/modern35-sync.test.mjs tests/candidate/modern35-client.browser.test.mjs
```
