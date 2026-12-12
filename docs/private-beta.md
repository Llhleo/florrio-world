# Isolated Florr phone beta (not a production cutover)

This is a single-player, one-access-code preview. It does not share the legacy
listener, routes, accounts, database, or operator interface. Never use the
legacy save directory or publish this worker, the test fixture, or the old
admin endpoints through the beta edge.

- Stage a separate copy of the reviewed source, a matching candidate
  `world_cf6185d2_local_gateway` binary, and privately provided hash-matching
  cf6185d2 browser assets. The launcher checks both asset SHA-256 values;
  do not substitute an unverified current download for the pinned files.
- Use Node 22+, a dedicated non-root user, a fresh owned save directory (0700),
  and a private file (0600) containing a single cryptographically random
  32-character base64url access code (24 random bytes). Keep the code out of
  commands, URLs, logs and the repo.
- Allocate an unused high loopback port. A dedicated HTTPS tunnel/reverse
  proxy must preserve the precise external hostname and upgrade requests, honor
  no-store/disable caching, and terminate trusted TLS. Do not use an existing
  vhost, edit the legacy proxy, or add a public inbound port. If TLS or
  isolation cannot be verified, leave it unpublished.
- Run `node tools/candidate/private-beta.mjs --origin https://BETA_HOST --access-code-file CODE_FILE --assets PRIVATE_ASSET_DIR --binary GATEWAY_BINARY --save-dir NEW_SAVE_DIR --port EDGE_PORT --loopback-tls-tunnel`.
  The listener is 127.0.0.1 only. Use a separately named service with resource
  limits and no legacy filesystem write access. Remove the route and stop
  only that service to roll back. No old process restart is required.
- Before sharing the address: bring up the same setup with a disposable save.
  Check certificate, login with a code, actual native Ready, Garden
  movement, and reload; independently verify no-cookie HTTP/WSS denial and
  that the admin and catalog routes are not proxied. Verify the old service
  before and after. Switch only this preview to a fresh save and rotate the
  smoke-test access code, so the first real visitor gets a clean profile.
  The code is shared only with the owner; sessions last at most two hours and
  a fresh login invalidates the old cookie and sockets.

For the native cf6185d2 HTTPS startup compatibility, the private launcher
also accepts `--private-https-startup`. Do not supply it for an unverified
origin or to expose this single-player edge as a public game service.
The startup mode does not modify the WASM, separate actual-host account
callback, or the HTTP, cookie and WebSocket origin checks.
