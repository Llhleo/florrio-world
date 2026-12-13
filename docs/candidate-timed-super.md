# Candidate gateway: timed Super

The new server uses one steady clock shared across all connected guests and
all loaded maps. The legacy server does not run this clock. This is a private
pacing choice, not a claim about the live game's odds.

- Default: first opportunity 30 minutes after gateway startup, then 30 minutes
  after each success or an interval skipped because the previous timed Super
  is still alive. Restarting the gateway restarts the timer. Missed intervals
  are never replayed in a burst. Existing natural rarity rolls stay in place.
- Set `FLORR_CANDIDATE_SUPER_MINUTES=0` and restart the candidate gateway to
  disable just the timer. Positive whole minutes 1–1440 are accepted; malformed
  overrides fail startup. Unset for the default.
- Poll only at a completed shared simulation tick, no work on the maps until
  due. At most one timed head across all maps; a still-live timed head blocks
  the next interval even when its map is inactive. Try occupied maps with
  living, connected flowers in rotating order. If none is eligible or safe,
  keep one opportunity and retry no sooner than one minute later. A fully idle
  server doesn't simulate or bank an offline backlog.
- Only authored, enabled, positive-density polygons at difficulty ≥42.5.
  Skip dedicated Gamblers, point spawners, forced tiers, caps below Super,
  unmet initial delays,
  and regions with a live natural Super from that area or any current natural
  or admin Super inside. Sample an existing weighted monster or boss with
  supported Ultra and Super rows. Check up to eight eligible polygons per
  map, at most 32 placements each. No substitute area, teleport or deletion.
- The ordinary [birth perimeter](natural-spawn-safety.md) and terrain/body
  collision rules apply. There is **one bonus head**, not a permanent density
  increase. It does not need an empty regular slot and leaves every ordinary
  refill deadline intact. Respect the hard entity limit and drop reserve,
  including space for chain segments. The active region reports that one
  extra occupied slot only while the timed head exists.
- The timed head is a real natural monster, counted and manageable by admin.
  The event log includes `mob-spawn`, `rare-spawn`, and `timed-super` with its
  source area ID. Its death or admin removal releases only the bonus slot.

Build `world_timed_super_test` and run CTest `world_timed_super` for the
fake-clock deadline, multi-map and anti-stacking tests, bounded retry, disabled
mode, candidate authority tick and eight authored-map checks. Also run
`world_spawn_safety`, `world_ecology`, and the existing gateway regressions.
