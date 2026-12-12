# cf6185d2: isolated mouse-to-Garden combat check

This check reuses the existing Garden simulation. It is **not** a game
listener, a live client recording, a deployment gate override or evidence of
the official damage formula. It does not read or write an account database.

1. Start the same verified synthetic browser guest as the native movement
   check. Click the rendered Ready control and wait for tick 3. A real
   rightward pointer movement advances one Garden simulation tick.
2. Render the disposable guest's first Basic and a fixed Ladybug target in
   tick 4. Confirm the client has consumed the pose, visible red target,
   renderer state and full normalized health before pressing the mouse.
3. Press the primary mouse button. The test accepts only a later, bounded
   command-7 control batch for epoch 1, following a receipt of tick 4. A
   neutral control can be retransmitted before the new press. Looking only
   at the first movement observation misses it. Unknown or truncated records
   and sequence gaps are not interpreted as attacks.
4. Replay the verified frames in memory. The pre-click frame must be
   byte-identical. In two deterministic worlds apply the same input once,
   clearing only the attack bit in the negative control. With this local
   seed and placement, the control must leave the target intact while the
   attacking Basic breaks on contact. The normal status projection must
   lower native HP, set the player's attack pose and remove the petal in
   tick 5. The Ladybug must still be visible on the canvas. The same snapshot
   must contain the native red amount, and the original canvas must paint
   `9` in red. A health delta without floating text fails this check.
5. Following the tick-5 receipt, release the mouse and center the pointer.
   Require a real subsequent zero-distance, non-attacking control. Verify
   the position holds and the original petal is gone in the tick-6 frame.
   Advance the existing simulation in 50 ms steps until the slot recharges,
   and publish one more snapshot (tick 7). The restored Basic must have a
   new handle, the old handle must stay absent, and the client must display
   the new Basic renderer. Both snapshots require native receipts.
6. A private test-only projectile then kills the Ladybug. Assert that its
   generation-bearing handle is retained, that the native canvas draws its
   uncapped post-armor damage, and that the later deletion is received.
   Separate interest tests verify actual own/mob body contact, Dummy
   lightning damage, poison color, no replay and the 400 ms expiry.

No native records are saved. Browser traffic remains in the fixture's
in-memory routes. A successful run covers this one local control path, not
a continuous multiplayer session, loot, save durability or device latency.

## Reproduce locally

Configure the normal test build first. Point `WORLD_CANDIDATE_ASSETS` at
the pre-existing hash-verified candidate directory, and `WORLD_BROWSER` at
the offline Chromium executable. Neither is bundled in these changes.

```sh
build=build/world/native
cmake --build "$build" --target world_cf6185d2_bootstrap_fixture \
  world_cf6185d2_authority_replay world_cf6185d2_combat_replay
ctest --test-dir "$build" -R '^world_cf6185d2_combat_replay$' --output-on-failure
export WORLD_CANDIDATE_BOOTSTRAP_BINARY="$PWD/$build/world_cf6185d2_bootstrap_fixture"
export WORLD_CANDIDATE_AUTHORITY_BINARY="$PWD/$build/world_cf6185d2_authority_replay"
export WORLD_CANDIDATE_COMBAT_BINARY="$PWD/$build/world_cf6185d2_combat_replay"
node --test tests/candidate/combat-replay.browser.test.mjs
```

The browser case skips when a required environment variable is absent;
a skipped case is not a pass. CTest separately exercises a synthetic
multi-control batch, malformed controls and the paired simulation.
