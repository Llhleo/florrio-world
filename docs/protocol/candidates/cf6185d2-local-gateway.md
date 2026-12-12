# cf6185d2 localhost preview

This opt-in development target binds only to `127.0.0.1`, never to the
Hong Kong host or existing production port. It does not enable candidate
selection, use the old database, or install deployment/systemd files.

```sh
cmake -S . -B build/candidate-local -DWORLD_ENABLE_CF6185D2_LOCAL_GATEWAY=ON
cmake --build build/candidate-local --target world_cf6185d2_local_gateway
node tools/candidate/local-gateway.mjs \
  --assets /path/to/exact-cf6185d2-assets \
  --binary build/candidate-local/world_cf6185d2_local_gateway \
  --port 17897
```

Open the printed `http://localhost:17897` from that computer (not a remote
IP). The directory supplied to `--assets` must contain the exact original
`client.js` and `client.wasm`. The launcher verifies SHA-256, generates a
loopback-only JS bridge and temporary web assets, and deletes the temporary
files on exit. It never downloads artifacts. Use a fresh local browser
profile and `Play as guest`; do not enter any account credentials. Restart
for a fresh in-memory run; the existing single-guest Garden seam may
remember its own synthetic identity only for this process's lifetime.

The native process serves a fixed set of assets and only the Garden/latency
WebSockets. It requires the exact hostname and port, enforces the exact
same local browser Origin on upgrades, rejects unrecognized endpoints, and
caps concurrent sockets (24), incoming frames (8 KiB) and traffic (240 frames
per second). `/healthz` correctly reports `productionReady:false`.
The native chat input accepts typing but this single-owner preview has
no chat delivery or local echo. The gateway consumes the known submit
record without retaining or relaying its content, so a message does not
block later movement, equipment or lifecycle commands.

There is no admin/account endpoint, persistence, or multiplayer. The
one game socket now runs the existing authoritative map router: the old
map and its entities are removed, a new baseline follows the transferred
player, and the operation is confirmed on a matching snapshot receipt.
Garden remains the initial map. This does not expose administrative
teleportation or open other discovery sockets. A usable local scene and
authoritative movement do not prove retail combat, player data, or release
readiness. Do not port-forward.

Acceptance against actual TCP rather than an in-memory socket:

```sh
WORLD_CANDIDATE_ASSETS=/path/to/exact-cf6185d2-assets \
WORLD_CANDIDATE_GATEWAY_BINARY=build/candidate-local/world_cf6185d2_local_gateway \
WORLD_BROWSER=/path/to/chromium \
node --test tests/candidate/local-gateway.test.mjs
```

### Connection lifetime and stalled peers

The 30-minute transport-age cutoff applies to unadmitted and latency
connections, not to a game after a successful guest hello. This does **not**
renew a private-beta login or bypass the edge's separate expiry or revocation.
An admitted game gets a WebSocket ping after 30 seconds of silence and times
out after 60 seconds without a response. Before admission and on latency
sockets, the idle timeout stays at 25 seconds with no automatic ping.

The single admitted game can queue 64 small outbound frames instead of 24
while a write stalls. The 64 KiB per-frame and 1.5 MiB total payload bounds
remain in force. Frames are ordered and never selectively discarded: the
codec is stateful. A persistent stall exceeding either budget still causes a
disconnect rather than replaying an unbounded backlog.

Run the deterministic CTest `world_cf6185d2_gateway_limits` for duration and
queue boundaries. To test real idle expiry, slot reuse, and a responsive
browser during an 85-second name-entry pause, set the three variables above
and run:

```sh
WORLD_CANDIDATE_IDLE_PROBE=1 node --test \
  --test-name-pattern='radio-stall|native home selection' \
  tests/candidate/gateway-idle.test.mjs tests/candidate/local-gateway.test.mjs
```
