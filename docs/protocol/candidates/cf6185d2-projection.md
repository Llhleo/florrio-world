# cf6185d2: connecting the existing Garden to the candidate renderer

This adapter is outbound only. It does not start a listener, mutate saves,
bind a session, acknowledge unparsed input or change the existing release.
Its caller must allocate generation-aware handles, decide visibility and
supply an authoritative `WorldEntityView`. New handles use `entity` once,
then `move` for position/face and `status` for changes to health/effects.
Never refresh an existing multi-component entity via a geometry-only full:
the native reader would then consume a payload for **every** component
already present. Use `erase` before reusing a slot with a new generation.

## Version checks

- Build `cf6185d2dc13ee53eb001bc77cf608c2106c6e61`, WASM SHA-256
  `bdb01c53285ef8b3cf8b70556845f896b289772119faecc5dd513df77a838959`.
  Instruction ranges below count unfolded, zero-based WABT instructions,
  excluding locals. No client or map asset is included here.
- f1460 1406–1535, 3884–4014: two skips after deletion count, one skip
  before records, unrotated u32le handle, low 15 bits slot. A zero handle
  ends the records. The block size ends at that terminator, before the
  six-byte empty command/footer suffix tested by the guest bootstrap.
- f1460 3997–3999, 4528–4568 and 29516–29534: header XOR 156; full bit 2,
  arriving bit 1; ordinary sparse records install only their fields. f1991
  1623–1693: component IDs 2 and 5 invoke f959 and f1195. Both streams
  use accumulated positive deltas XOR 1, raw 1 terminal.
- f1460 4659–5128, 7102–7270: the initial geometry payload is angle u16le,
  parent u32le, Y f32, X f32, radius f32 and flags u8. This initializes
  both interpolation radii. Sparse transforms use angle 3, parent 4,
  Y 5, X 6. f1044/f1989 field 50 installs a map kind and seed, both varuint.
  The resource-name table at 4524880 uses four-byte entries; all eight
  enabled maps keep their private-server IDs. Only Garden was rendered here.
- The request ACK, reveal tick and epoch are independent. The adapter has no
  per-client state; it does not derive any of those three from a game object.
  Native view field 72 carries the lobby flag; fields 73/80/81/82 carry
  center Y, followed handle, center X and zoom respectively.
- f1460 sparse dispatch at 30150: style 1/2, petal 7/8, flower flags/gaze
  11/12, hp/shield/flags 24–26, loot 33–35, effect flags 51, attachment
  68, petal owner 69, public name 71, mob flags/descriptor 85/86, projectile
  87/88, mob state 90, segment leader 103 and web 106. f479/f871 validate
  their nonzero descriptors separately. The catalogue used here is the
  existing server's catalogue. A client-side descriptor alone cannot grant
  access to a server item that is not in that catalogue.

## Native combat feedback

Snapshot commands follow the second post-entity skip byte, outside the
declared entity block. Each command is prefixed by `tick + 1`. f1460
64845–65308 applies the corresponding freshness test before invoking f2010,
so replaying an old snapshot cannot duplicate effects. Keep the zero
command terminator, two skipped footer bytes and final zero varuint.

| cf6185d2 f2010 command | Native payload | Behavior |
| --- | --- | --- |
| 66 | u32le handle, u8 kind, f32le amount | Absolute floating amount. Kinds 0, 1, 2, 3 select red, purple, cyan and pink respectively. The client owns placement, same-kind merging, animation and visibility preferences. |
| 39 | u32le handle, u8 strength | Native hit flash and own-flower shake. Strength is floor(damage / maximum HP × 255), clamped to a byte. Zero still uses the client's minimum flash. |

These are **not** the older client's command 99/58 IDs. Resolve feedback only
from authoritative health changes for the followed flower or a projected
target, including the Jungle Target Dummy. Do not infer damage from
interpolated health bytes. Preserve actual overkill numbers and retain an
already-projected killed mob's native handle for its 400 ms fade,
since deletion precedes command execution and can arrive before rendering. An unseen mob has no native
anchor. One flash per target per snapshot, and a bounded event budget
prevent command spam. An event cursor is scoped to the current world/life;
a refresh or map change does not replay old damage.

## Verification boundary

Run the CMake target `world_cf6185d2_projection_test`, then
`ctest --test-dir build/projection -R 'world_cf6185d2_projection|world_layering'`.
The tests read literal expected tags and fixed payload widths independently
of the writer, including a stale-generation deletion, map IDs, non-symmetric
coordinates, multi-byte seed/ACK, a damage update, a stack and a rejected
partial record.

A separate local no-forwarding Chromium replay bound only a synthetic guest
to the existing Garden instance, seed 42. A Ready click led to a drawn player,
an active Garden resource, and native Basic and Ladybug renderers. The caller
supplied one input tick; the client followed the same X change from 20736
to 20751.625 with Y = 24320. Contact changed the simulation's 100 HP to
91 HP and native normalized 255 to 232. Both entity slots cleared on their
respective deletes. No external requests or page errors occurred. This proves
the sampled outbound projection and **not** a live user input loop, persistence,
all maps, all mob effects, or a completed deployment.

## Functional petal state

This preview formerly hardcoded the live field 82 to 1 and the visible region
to 1200 units. It now derives both from authoritative vision so Antennae,
Mecha Antennae, talent vision and Goggles affect camera and culling together.
Changing or removing gear refreshes both; the lobby camera remains unchanged.

The native active-slot component uses f1460 sparse fields 28–32. f837 installs
the HUD component, and f911 reads the u16 recharge fraction and divides by
65535. Fields 28/29 are varuint counter/recharge; 30/31/32 are u8 flags, active
index and normalized HP. A missing counter is hidden; present values are biased
by one. Only equipped and unlocked **active** slots get records. Reserve slots
have no active simulation or HUD status. Per-socket generation-bearing handles
are cleared on death, quit, transfer or loss of the corresponding slot.

| Effect | Verified |
| --- | --- |
| Antennae and Mecha Antennae | Authority read, distinct wear flag, effective camera scale and far entity enter/leave after swapping or removing gear. |
| Golden Leaf | Ultra applies the catalogue's 0.825 multiplier to an already recharging Moon; removing it preserves progress and restores the old rate. The new HUD consumes that same authoritative progress rather than inferring the timer from client item descriptions. |
| Faster | Common adds 0.5 rad/s to the authoritative orbit rate; unequip removes it. The individual petals follow authoritative transforms. Native field 21 writes the signed rate to flower +192, which f4586 smooths for the dial. Verified base rate from the pinned client and positive/negative packet values. |
| Active slots (not reserve) | Local pinned browser loaded five fresh Basic slot-state components from the real candidate gateway. Wire tests separately validate counter, partial recharge, disabled flag, health and active index. |

The catalogue audit examined the 118-entry legacy source plus the preview's
separate Fossil entry. The verified overlay changes Golden Leaf damage, not
its recharge attribute; no server timing change was needed for Golden Leaf.
A preliminary literal cross-check found 64 of the 95 catalogue attribute
names in shared world code; that is an audit queue, not a completeness score:
some relationships are implemented in code with a different name (e.g.
Mecha Antennae/Mecha Missile activation and summon descriptors), and several
fields do not claim a gameplay effect. No claim of 119-petal parity follows
from the named runtime and browser checks.

## Native mana bar

In this pinned build, sparse tag 15 is an unsigned byte. f1460 writes it to the
flower component at +144; f1274 normalizes it into the native health appearance
at +28. The older upstream encoder's tag 11 is not interchangeable with this
build. Initial and status projections use the authoritative mana and capacity:
0 hides the bar when dead or when no capacity exists; 1–255 represents a
visible, empty-to-full pool. It is not an additional DOM or canvas overlay.

The projection regression checks initial values, depletion, and clearing the
last mana source. The isolated pinned-client browser test adds a Magic Leaf
to a synthetic guest through the world loadout and requires both the native
mana byte and a visible blue stripe after actual regeneration.
