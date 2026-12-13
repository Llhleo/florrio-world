# New-server invited multiplayer
- Preserve the original client and owner save. Keep legacy and single-player defaults unchanged; require explicit multiplayer staging.
- Separate admission tickets; fresh login never revokes other browsers. Bound sessions and live sockets.
- Use per-account sessions over a single authoritative map router; serialize world steps. Project nearby players using native entities and connect chat to the native feed.
- Keep the existing owner database, and save each additional guest independently. Confirm two distinct browsers share a battle, exchange chat, and recover the same separate profiles after reconnect.
- Only consider live rollout after isolated verification. Never expose the admin transport or import old-server accounts.
