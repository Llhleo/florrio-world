# Nine-player local public entrance rehearsal

Baseline 95fbb4059b3a1ac90548adcd40ba369228ba0939; the tested production
and simulation sources match a6fcdb61. All traffic stayed within a fresh
localhost gateway and edge. The TLS certificate, admin credential, browser
profiles, and accounts were disposable test fixtures. No deployed site,
old service, official account, or real save was used.

The existing 50-connection test exercises WebSocket admission and actual
identity replies, not 50 simultaneous playable flowers. This separate
43.51-second acceptance uses **nine independent stock CF browser guest
profiles that actually click Ready**, with nine living Garden views and
nine corresponding online profiles and save directories at once.

- The first pair actually moved and exchanged bilingual nearby chat before
  the other seven joined. With all nine in play, they still saw one
  another's authoritative movement and exchanged nearby messages.
- A temporary administrative pause returned 503 to one additional local
  upgrade while all nine existing player sockets stayed online. The first
  pair's movement and chat during the pause passed; reopening didn't
  revoke their browser identities.
- When the ninth browser navigated away, the roster reported eight online
  and retained the ninth save offline. Its original profile then rejoined:
  nine online, nine total saved identities, no new directory or duplicate.
  The first two browsers still had one game socket each, the same render
  handles, and could continue sending nearby chat.

This crosses the old fixed eight-player boundary for the current public
candidate. It is **not** an unlimited-player, frame-rate, hardware,
bandwidth, or real Hong Kong capacity claim. No rate budget or storage guard
was disabled or saturated. The variation uses a single denied attempt, not
a discovery sweep or load test. Invitation-mode limits and the current
35adb4f release stop are unchanged.

```sh
WORLD_CANDIDATE_CAPACITY=1 WORLD_BROWSER=/path/to/chromium \
WORLD_CANDIDATE_ASSETS=/path/to/pinned-cf-assets \
WORLD_CANDIDATE_GATEWAY_BINARY=/path/to/world_cf6185d2_local_gateway \
node --test --test-name-pattern='nine native' tests/candidate/native-multiplayer.browser.test.mjs
```
