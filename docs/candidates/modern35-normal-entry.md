# 35adb4f supported-entry check (2026-12-18 UTC)
Scope: the actual stock compatible client against one **authorized loopback**
candidate with a disposable synthetic account. This is not a public
deployment step; neither the stable server nor an official account is touched.

## What can be supported based on the public match
- [Upstream main a0abfa70](https://github.com/xcx0902/florrio-world/commit/a0abfa70a45b0aff070b3277db6d0ec4998b8ddf)
  is timestamped 2026-12-18 15:28:38 UTC and fixes missile health.
  The GitHub API list had only `main`, no releases or tags, and one open
  PR unrelated to a matched 35adb4f build. Its [normal guest project setup](https://github.com/xcx0902/florrio-world/blob/a0abfa70a45b0aff070b3277db6d0ec4998b8ddf/INSTALLATION.md)
  is for its [declared protocol build](https://github.com/xcx0902/florrio-world/blob/a0abfa70a45b0aff070b3277db6d0ec4998b8ddf/protocol/README.md):
  52618cae, not 35adb4f. A non-user fork updated the same day also pinned
  [52618cae in its public main](https://github.com/xzx19731202-debug/florrio-world-123/blob/main/server/wire/protocol.hpp).
  Upstream GitHub metadata did not declare a license; public access is not
  itself permission to redistribute official assets.
- Official [m28.io](https://m28.io/) is described as an internal company
  website; these checks found no documented public self-host SDK or paired
  guest server for 35adb4f. In the December 18 23:06–23:07 UTC recheck,
  the ordinary [florr.io](https://florr.io/) home page loaded with a public
  `client.js` URL for 35adb4f26da97ae97769676c24d3f4136108e638. Clicking
  **Play as guest** left the canvas at **Connecting...** through repeated
  observations. No account, sign-in, CAPTCHA, restricted route, or packet
  inspection was used, and no game world was reached. This is a finding
  about that cloud session, not a claim the official game is unavailable.
  The official canvas Changelog was readable: its newest visible entry
  was December 11, 2026 (web guest account-link prompting at level 50 and
  mandatory linking from 75). The December 10 entry describes damage
  and body types, balancing, and configuring training dummies from the
  crafting menu. The visible top date does not establish when a binary
  was published. Upstream still resolved to the same a0abfa70 commit.
- A profile labeled **v12** is not automatically compatible. Public 52618cae
  source declares identity/profile commands 91/72 and 1190 inventory
  entries, 142 progress bytes, 14 talent bytes, and 85 species × 8 gallery
  display ranks. The project-owned CF proof uses identity/profile 55/27,
  1200 inventory entries, 142 progress bytes and 85 species × 8 gallery
  ranks. None establishes the 35adb4f profile shape or ninth-rank gallery
  support. The stock client's public catalog is not a save-layout witness.

Needed to continue genuine migration: an official or properly licensed
**35adb4f-matched** server implementation or documented test environment and
supported same-origin configuration for the unmodified assets, the normal
guest/identity integration for that setup, and versioned **application**
profile, first-world and subsequent input definitions. The user does not
need to provide a password, token, account export, or official packet capture.
After this is available, verify by entering with an isolated fresh guest;
then cover real movement, combat, map changes, equipment, re-login, saves and
mobile. Do not import a different build's contract or change identity checks
to force admission.

## Executable gate for that legitimate local implementation
```sh
node tools/candidate/modern35-entry-gate.mjs http://localhost:12345 /path/to/chromium
# Optional: --portrait
WORLD_MODERN35_ASSETS=/path/to/35adb4f WORLD_BROWSER=/path/to/chromium \
  node --test tests/candidate/modern35-entry-gate.test.mjs
```
Serve the pinned JS/Wasm without compression, with the correct MIME and
Content-Length, from the exact local origin. Their anonymous static requests
pass through a bounded byte-for-byte verifier. The HTML, state, and ordinary
login requests are not rewritten. The approved local gameplay socket route
is `/world/socket/world-map-N`; monitor only whether it received a response
event, not packet contents. The gate permits no external HTTP/WS, no redirects
for assets, never clears account gates, and makes no synthetic game reply.

It clicks only recent **native Canvas** prompts, then checks that the same
build actually paints the synthetic `Probe35` on the Garden HUD alongside
`Lvl 1` after normal Ready. Prepare that nickname in a vetted new test guest
profile; the gate does not use a real account or access storage. If any stage
is missing the CLI exits 2 with its reason. A generic web page, catalog
export, guest button or even Ready by itself does not pass; earlier audit
tests are not accepted as scene evidence. Even a complete first scene only
sets `firstSceneVerified`, never `canDeploy`.
