# Seeded Pyramid member saves (offline candidate only)

This changes the candidate's **resume boundary**, not the deployed routes.
The ordinary world index still does not enable Pyramid. The optional native
fixture has a private WorldRouter and registers the exact pinned maze only in
that process. Latest and compatible clients' complete wall layers are checked
for seeds 77 and 1 before the geometry is passed to that process.

- Pyramid live/dead actors are written using a domain-separated digest of
  their geometry and region seed. Ordinary authored maps retain exactly their
  previous map hash and blob format. Pyramid checkpoint records and arbitrary map names remain outside the whitelist.
- On resume, compare the map identity, bound digest, live position and
  equipment **before assigning a route owner**. A rejection does not select
  the wrong map or create a player; an opened empty resource may be cached.
  A normal repeat connection before Ready can re-stage the same authorized
  snapshot. Bare legacy Pyramid hashes are not guessed or silently accepted;
  ordinary saves are unchanged.
- The fixture initializes two disposable members on the same seed. Normal
  input moves one without moving the other; a living disconnect/reconnect
  retains that member's one body and retires the old controller. A fresh
  host reopens both actual SQLite saves (one alive, one dead). The live
  player preserves position, HP and loadout, and the dead player receives a
  separate protected life in the same maze. Seed 1 is rejected on both
  saves; merely changing the seed while keeping the geometry digest is
  also rejected. A blocked position cannot install route ownership.

This is not an allocator for simultaneous parties nor a timer or claim
about the original server's rotation/checkpoint policy. It does not retain
monsters across restart, touch production or use any real account. It requires
an explicitly registered resource using the correct seed and geometry.
The private old/new CF and latest-client qualification gates are unchanged.

```sh
cmake --build build/world/native --target world_m28_pyramid_resume_fixture world_cf6185d2_local_save_test
ctest --test-dir build/world/native -R '^world_cf6185d2_local_save$' --output-on-failure
WORLD_CANDIDATE_ASSETS=/path/to/cf WORLD_MODERN35_ASSETS=/path/to/35 \
WORLD_PYRAMID_RESUME_BINARY="$PWD/build/world/native/world_m28_pyramid_resume_fixture" \
node --test tests/candidate/modern35-pyramid-resume.test.mjs
```
