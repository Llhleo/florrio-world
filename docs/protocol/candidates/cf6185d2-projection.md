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
