# Original Florr m28: stock build recheck, 2026-12-18 18:50 UTC
Only public sources and our temporary checkout were checked. Neither the
live Hong Kong service nor official guest/account flows were exercised.

| Primary source checked | Observed, not inferred |
| --- | --- |
| [Official homepage](https://florr.io/) and [public changelog URL](https://florr.io/changelog) | Normal unauthenticated GET returned HTTP 403 for both at 18:50:33 UTC. No current script reference or original homepage release claim can be made from this check. |
| [Known official JS](https://static.florr.io/35adb4f26da97ae97769676c24d3f4136108e638/client.js) | HTTP 200; 143,283 bytes; SHA-256 `04ba73528164ec69d1a89512e6a4e28621c990322ca0c18239722191f6de63e1`. |
| [Known official Wasm](https://static.florr.io/35adb4f26da97ae97769676c24d3f4136108e638/client.wasm) | HTTP 200; 12,788,643 bytes; SHA-256 `4bebcfe64deec65a1920bc1e42aa45f7c3bb971c9f712cf671f9e6496e0084d2`. The two matching objects establish that the known package is still served, not that it is newest. |
| [Upstream head](https://github.com/xcx0902/florrio-world/commit/a0abfa70a45b0aff070b3277db6d0ec4998b8ddf) and [releases](https://github.com/xcx0902/florrio-world/releases) | GitHub's public API returned one branch, `main` at `a0abfa70` (2026-12-18 15:28:38 UTC, missile health); no tags/releases and one open PR unrelated to the matching build. The primary [protocol documentation](https://github.com/xcx0902/florrio-world/blob/a0abfa70a45b0aff070b3277db6d0ec4998b8ddf/protocol/README.md) lists seven builds ending at active `52618cae`, not `35adb4f`. |
| [FlorrClient source entry](https://github.com/eLecCap1taL/FlorrClient/blob/main/florr-client/main.js#L260) | Its Electron window loads the public florr.io site. It is not a paired authoritative game server for 35adb4f. No such published compatible service was found in this check. |

## New stock asset readiness result (not an end-to-end result)
Previously only six sample files had been decoded by FFmpeg. Now the exact
published 35adb4f pair is independently SHA-pinned in the tool, and **all
257 embedded sound payloads** (896,884 bytes) decoded successfully using
Chromium's native `OfflineAudioContext.decodeAudioData`. All 257 yielded
finite, non-silent PCM without network requests or an audio device. One
48 kHz run reported 2,850,552 total frames, each clip mono, 2,661–49,632
frames each. This checks sound assets and browser format support, not
which in-game events trigger playback, mix controls, settings persistence,
Safari/iPhone support or the official multiplayer client lifecycle.

```sh
WORLD_MODERN35_ASSETS=/path/to/35adb4f WORLD_BROWSER=/path/to/chromium \
WORLD_CANDIDATE_ASSETS=/path/to/cf6185d2 \
node --test tests/candidate/modern35-audio.browser.test.mjs
```

## Minimum legitimate missing inputs
The original-client route stays separate from any local substitute. The
existing [normal-entry gate](modern35-normal-entry.md) already established
stock guest UI, not a matching profile/first world. A future playable
candidate needs a source of permission for packaging or using the original
client on the intended authorized host; an identified same-build publisher
or properly licensed server/test service with its supported endpoint
configuration and **normal guest enrollment**; and its documented
application profile and first-world contract or a working paired test
deployment. No real user's credential, token, new guess at an identity
protocol, or active-server change is required by this report. With a
matched candidate, run the existing entrance gate, then check movement,
combat, portals, save/reconnect and actual audible settings on desktop
and mobile before treating it as a potential Hong Kong rollout.
