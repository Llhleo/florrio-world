# Bulk unlock on the combined admin panel

Only the **new-server** tab gains this action. It lists previously saved
new-server players, with name, public ID suffix, level, and queue status. An
admin must explicitly choose and confirm up to 100 targets. The old login
continues to provide authentication; its API receives only the existing
catalog check for new tab authorization.

Each selected account records an independent, durable request. When that
account next logs in, one SQLite transaction updates only its inventory,
level, and the request state. It advances to Lv200 with the five slot talents
enabled (10 primary and 10 reserve), fills every supported rarity of existing
petals to at least 20 copies including Fossil, and permits 993 TP. Optional
full talents selects every available node. Existing equipment, extra stock,
achievement and gallery counters, other accounts, identity, and save
location stay unchanged. Dead accounts stay dead until the normal respawn
flow runs. Live sessions are not kicked. Only an authenticated re-login
applies a requested change, not a map change or ordinary game respawn.
A request can be queued again; minimum-stock top-ups don't double inventory.

Release: the new API shares the existing dual-panel companion, not the
public game gateway. On the **trusted HTTPS admin origin only**, route
`GET /admin/preview/players` and `POST /admin/preview/players/unlock` to
the existing loopback admin companion using the same exact Host/origin rules
as its status and admission endpoints. Do not expose the worker's internal
routes to nginx public game hosts. The legacy /admin/api route stays unchanged.
Before changing the live panel, verify certificate hostname and full trust
chain without bypasses, preserve the admin cookie/CSRF rules, and use a staging
save for the first unlock. Do not execute real unlocks on any player without
an explicit admin selection.
