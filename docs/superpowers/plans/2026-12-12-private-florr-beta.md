# Private Florr beta Implementation Plan

**Goal:** Run the single-player candidate behind a separate, authenticated HTTPS origin without changing the old server or save.

**Architecture:** Keep the gameplay gateway loopback-only. A narrow, separately bound edge checks the exact origin and a short-lived cookie, then forwards only known client asset/discovery/socket routes. TLS terminates in the dedicated tunnel or local test. No admin route is proxied.

- [ ] Add red tests for exact HTTPS mapping and unauthenticated HTTP and WebSocket denial.
- [ ] Implement fixed-origin private edge, allowlist routes and avoid forwarding browser credentials to the gateway.
- [ ] Test public-facing shape locally, including real native HTTPS lobby/Ready, reconnect and authenticated WSS.
- [ ] On HK, confirm credentials and artifact transfer, use a fresh directory/synthetic account, keep existing service and store untouched. Verify TLS and unauthenticated denials before sending the owner the link. Stop the beta quickly if authoritative play or the old service fails.
