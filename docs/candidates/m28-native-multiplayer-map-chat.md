# CF multiplayer map chat and Abandon game

Scope: pinned cf6185d2 browser and project-owned gateway on the reserved
localhost test domain, two fresh synthetic guests in independent Chromium
contexts. This is a browser regression on the local candidate, not a
deployment, official 35adb4f gameplay, or device-Safari claim.

## Reproduced local regression and fix

The stock desktop client used a complete, contiguous 76 → 56 (status 3)
→ 62 when first abandoning Garden. After choosing Desert in the native
picker, being assigned a live body, and chatting, a second actual **Abandon
game** can use contiguous 76 → 62 instead. The server's reliable ACK then
stalled before both records because it required the explicit status. The
second guest stayed at Loading; the other remained in Garden. Single-guest
direct Desert → Abandon did not reproduce the failure.

A bound, living actor with an explicit non-Garden home choice can now
complete that compact voluntary leave on the same connection. Other
sequences continue through the existing status gate, especially death and
Continue. No partial, wrong-epoch, out-of-order or embedded Ready is accepted.
A duplicate completed exit is a no-op and cannot suppress a later Ready.
The old server, official client package and production launch configuration
are unchanged.

## Tests

- Native authority test: valid compact leave and restart of play, malformed
  and replay cases, preserved equipment/TP/name, protected Garden respawn,
  existing death race, and 11 map transfer/combat legs.
- Browser fixture: real canvas guest/name/Ready, peer movement, bilingual
  nearby and same-map broadcast; an actual native departure and Desert
  selection; four local-echoed messages in both scopes/directions but no
  remote delivery between maps; a later native Abandon and Ready; and
  recovered bidirectional whole-map chat in Garden without reconnecting.
  The test does not assume the new safe Garden spawn is in nearby range.
  The existing final explicit gateway restart separately checks two guest
  identities and resumed same-map chat.
- Lifecycle and multiplayer authority tests protect the existing death and
  multi-connection rules from the compatibility fix.

```sh
WORLD_BROWSER=/path/to/chromium WORLD_CANDIDATE_ASSETS=/path/to/cf6185d2 \
WORLD_CANDIDATE_GATEWAY_BINARY=/path/to/world_cf6185d2_local_gateway \
node --test --test-name-pattern='Public m28.localhost' tests/candidate/native-multiplayer.browser.test.mjs
ctest --test-dir /path/to/build -R 'world_cf6185d2_(multimap|lifecycle|multiplayer)$' --output-on-failure
```
