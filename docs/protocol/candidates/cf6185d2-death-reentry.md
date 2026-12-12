# cf6185d2 death and Ready re-entry

Verified offline against the exact cf6185d2 client SHA using a fresh Chromium
context and an in-memory synthetic socket. A followed player with normal
component geometry, layer 6 and health byte 0 renders `You were destroyed by:`
and the native `Continue` control. No death-source field is needed for the
fallback name. This observation does not establish a mob-specific kill source
or the teammate Revive control.

The **settled** Continue control emits these consecutive reliable commands:

| Command | Payload | Native proof |
| --- | --- | --- |
| 76 | none | Clicking Continue emits this first lifecycle record, followed by exactly five bytes in the observed fixture batch; earlier pending controls may precede it. |
| 56 | one byte, observed value `2` | After the server fixture ACKs only 76, this record moves to the head with exactly three remaining bytes: its `2` and the next sequence/command. |
| 62 | none | After ACKing only 56, the native client retransmits 62 alone with no remaining bytes. |

Sequence values vary with ordinary browser traffic; the commands are not
hard-coded to particular sequences. Removing the dead entity, clearing the view's
follow and projecting lobby flag 4 displays Ready in the original client. Its
next click emits command 104 with one byte `1`. Full geometry for a new
generation then installs a live, rendered player; the test checks health 255,
the new followed handle, the authored coordinates, and the centered sprite.

This first browser fixture verifies the wire and screen, not production save
persistence, actual death-source names, or respawn protection timing.

```sh
c++ -std=c++20 -O2 -Iserver tests/native/cf6185d2_respawn_fixture.cpp -o /tmp/cf-respawn-proof
WORLD_CANDIDATE_ASSETS=/path/to/cf6185d2 WORLD_BROWSER=/path/to/chromium \
WORLD_CANDIDATE_BOOTSTRAP_BINARY=/path/to/bootstrap-fixture \
WORLD_CANDIDATE_AUTHORITY_BINARY=/path/to/authority-replay \
WORLD_CANDIDATE_RESPAWN_BINARY=/tmp/cf-respawn-proof \
  node --test tests/candidate/native-respawn.browser.test.mjs
```

The authority browser test uses the same original client and a single live
`WorldInstance`. It causes one controlled death through a private test pipe,
then routes genuine button-generated frames to the actual candidate server
session. It proves that the old avatar dies, Continue opens the lobby, Ready
creates a new life, both simulation protection timers start at approximately
five seconds, and the new avatar renders in Chromium. The trigger is not part
of the network protocol. This does not test production storage, ordinary mob
kill attribution, or teammate Revive.

```sh
cmake --build /path/to/configured/build --target world_cf6185d2_authority_replay
WORLD_CANDIDATE_ASSETS=/path/to/cf6185d2 WORLD_BROWSER=/path/to/chromium \
WORLD_CANDIDATE_AUTHORITY_BINARY=/path/to/configured/build/world_cf6185d2_authority_replay \
  node --test tests/candidate/native-authority-respawn.browser.test.mjs
```
