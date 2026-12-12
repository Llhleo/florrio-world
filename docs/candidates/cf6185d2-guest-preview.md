# cf6185d2 · isolated native guest-client preview

This is not the public game host and never serves player traffic. It consumes
separately acquired, matching client.js and client.wasm files, checks SHA-256,
adapts two original *JS* call sites in memory, and leaves the WASM untouched.
Only guest map/latency discovery and reserved world test sockets map to a
virtual localhost origin. No hostname check, Passkey, OAuth or game packet
encoding is changed. Old protocol/layout/saved profiles are never loaded.

Run from the repository root with installed Playwright dependencies and
Chromium. For the real browser gate **both variables are required**. Without
them the named external-input tests explicitly skip.

    WORLD_CANDIDATE_ASSETS=/path/to/cf6185d2 WORLD_BROWSER=/path/to/chromium \
      node --test tests/candidate/native-preview*.test.mjs

The Chromium fixture uses a new ephemeral profile and in-memory responses; it
never calls an official site, exposes a local port, or forwards a socket. It
boots the real client, observes the native guest button being drawn, invokes the
original catalog function (119 petals including Fossil ID 119), and clicks
Guest. The synthetic latency endpoint echoes only an ordinary single zero
byte. The original browser then emits a game greeting to a simulated map
socket. The test compares it to a reconstructed greeting containing only public
build IDs and empty guest data (86 bytes, SHA-256
`84326ef0b86da17b6300d8eb527d771318de6ed5ef2335ad779d25f4780ca9f1`).
For a server-side parser test, the optional `onAnonymousGreeting` callback
receives only that exact reconstructed message after comparison.

For numerical comparison, pass `onNativeCatalog({ petals, mobs })` to the
fixture. It returns 119 petal rows and 73 monster rows from the two version-
pinned native exporters without opening the map socket. Each row contains the
original display attributes, not inferred server statistics or hit rules.

### Server-to-client acceptance gate

To exercise the candidate C++ reply fixture, build `world_cf6185d2_bootstrap_fixture`
and set `WORLD_CANDIDATE_BOOTSTRAP_BINARY` to its executable path alongside the
two browser variables. The fixture CLI takes `--bootstrap identity` or
`--bootstrap profile` / `--bootstrap snapshot` and prints the ordered local
binary frames as one hex line each. These cases explicitly skip if that third
input is absent.

Replies are accepted by the browser harness only after an exact fresh greeting
on the simulated map socket. No forwarding, production account, saved profile
or authentication state participates. All outbound HTTP is fulfilled from
memory or aborted, and the WebSocket interceptor never connects to a server.

The browser test distinguishes title/greeting, identity-only, and candidate
profile stages. Identity acceptance requires the real client to write the
synthetic marker into its isolated browser storage. Profile acceptance also
requires its native ready flag, the fixture nickname, the count in Fossil's
first inventory slot (1190), and a marker in progress byte 141. `Ready` canvas
text is reported separately and never substitutes for those fields. Canary
checks ensure a greeting without a reply is not called an identity or profile,
and that a valid identity reply alone cannot pass the profile gate.

A separate test waits for the profile and the browser's first pending request
before injecting a deliberately empty snapshot at epoch 1, tick 1, ACK 1.
The local C++ decoder classifies the browser's actual epoch/tick receipt `1/1`
and following epoch/sequence request `1/2`. The profile-only control observes
the original pending `1/1` request without either later event. Only bounded
frames from the same verified fresh test socket enter the in-memory decoder;
reports contain just fixed observation labels.

This is acceptance of a synthetic profile and an empty snapshot's transport
sequence, not a populated world baseline or delta, world entry, actual saves,
player movement, multiplayer, or parity with official server behavior. A
successful preview does not permit activation.
