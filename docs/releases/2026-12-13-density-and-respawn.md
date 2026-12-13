# High-zone density and safer respawns

The Jungle screenshot is a visual target, not a source of official density measurements.

- **Both servers:** the base target for ordinary high-difficulty spawn zones is 250%, with an independent, persistent 50–400% control on each admin tab. Adjusting the control does not forcibly delete live mobs. Hard placement, population, and entity limits still apply; a target percentage is not an exact visible mob count.
- **Natural birth safety:** a newly placed mob body must leave a 200-world-unit gap between its own edge and every active player's body edge. Existing movement, intentional admin placement, and scripted combat summoning keep their own rules.
- **New server only:** a confirmed respawn has five seconds of damage/status protection and is excluded from hostile mob acquisition. A genuinely living reconnect does not get a fresh shield.
- **New server only:** the gateway attempts a timed Super every 30 minutes. There is at most one living scheduled Super at once; ordinary natural Super rules remain separate. No scheduled birth is forced when all eligible maps are idle or have no safe site. The pending attempt retries at most once per minute.

The legacy patch in this release is incremental from the previous d4607c1 dual-server package; its input already contains the previous d78aca8 Hel/combat patch. Keep the older and m28 stores separate.

The new gateway now schedules fixed 50 ms simulation frames from monotonic deadlines rather than waiting 50 ms after work. A short stall can recover one frame; long stalls reset the schedule rather than bursting through queued frames. The advertised petal angular rate is not arbitrarily lowered. Revived players also receive a fresh native life/petal projection and can immediately regain movement controls.
