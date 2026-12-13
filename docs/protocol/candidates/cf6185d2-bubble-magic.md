# m28 Bubble and magic corrections

These changes start from the m28 `981c34ff` release. The shared simulation
changes are opt-in for the candidate's rules; the legacy host keeps its
previous behavior. The mana bar uses the pinned client's own renderer.

- Preserve a fresh defense press that was released in the same 50 ms world
  step. Latest movement still wins, and an expired or rejected input does
  not carry a Bubble press over to another frame.
- For zero-reload Bubble variants, count the first ready tick toward the
  activation delay. Do not backdate a swap or a petal waiting for mana.
- Normal Bubble keeps the recorded impulse and stacking behavior, but uses
  the preceding Moon position as the recoil anchor when orbiting Moon.
- Magic Bubble pushes in the direction of fresh movement, excluding residual
  knockback and portal pull. It does not pop when stationary. The original
  mana charge/reload, non-stacking rule, and catalog tuning are retained.
- Magic Stick keeps orbiting while blocked by mana or summon limit. It
  remains ready but does not bank a sequence of summons, so normal timing
  resumes after the first recovery summon.

Regressions check quick taps, repeated held defense, opposing impulses,
Moon anchoring, stationary/reversed Magic Bubble, Magic Stick recovery,
the remaining magic sources/consumers, and the real native mana canvas.
The ordinary Bubble impulse is backed by the archived Sewers fit. Magic
direction and timing changes correct observed private-server defects and
are not a claim of exact matching to the current official server.
