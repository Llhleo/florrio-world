# Candidate local preview save and process restart

The inspected cf6185d2 preview can now use a **separate private save
directory**. This is an opt-in single-guest, loopback-only mode. It opens
no public route, leaves the legacy server, database and schema untouched,
and does not change the release gate.

## What is recorded

- The first empty guest greeting creates a random 256-bit credential
  in the candidate-specific namespace. The original client stores it
  in its own local browser origin. The save contains only its SHA-256
  digest; the guest public ID and cosmetic name are separate. The
  candidate admin bearer is unrelated and cannot authenticate as a guest.
- The server serializes its existing WorldInstance transfer snapshot into
  a marked SQLite schema: compatible map and source fingerprint, safe
  position, health, maximum health, level, mana, talents, loadout and
  checkpoint. Health/progression fields are from the authoritative world,
  not wire values supplied by the browser. Ephemeral connection/entity/life
  identifiers are not persisted or restored.
- SQLite commits on first Ready, an observed map change, a changed state
  at 250 ms intervals, and disconnect. The preview rejects absent,
  malformed and unknown credentials before any profile is emitted.
- On next Ready, the existing router selects the saved map, checks its
  fingerprint and geometry, and uses WorldInstance::accept_transfer to
  materialize a fresh process-local actor with the restored state. A saved
  location or equipped rarity that no longer validates is a hard failure,
  not an unannounced reset to Garden. A separately opened, unrelated
  database is refused before SQLite can migrate or write it.

- A settled death commits a separate candidate-only row before the death
  frame is emitted. The next Ready after a process restart does not reuse a
  stale, critically injured live snapshot. It restores the same account and
  progression and takes the real checkpoint respawn path, with full derived
  HP and the usual five-second protection. Simply opening the lobby does
  not consume that respawn; another living save atomically clears the
  marker. Living restarts preserve current health, including 1-byte low HP
  values. A rollback still reads the unchanged v1 living record.

This is not a new live save service. The proof does not cover power loss
before commit, party state, all active combat/effects, full inventory/economy,
or migration of production accounts. The browser same-origin credential is
required; another port or host does not carry it across. Losing that token
does not silently reset the existing guest's directory. Deaths before the
additive journal was installed cannot be inferred from an old low-HP save.

Native bootstrap observation: the client sometimes queues discovery and
metadata before seeing the profile, then sends the complete sequence
`1=83, 2=10, 3=30`. The session accepts that exact bounded, parsed
ordering and waits for tick-1 receipt before lobby tick 2. The earlier
`1=30`, then `2=83` flow remains accepted. An incomplete or unknown
batch is not acknowledged by the alternate path.

## Rehearse

Use the hash-verified local candidate assets and a fresh private directory
(mode 0700). Keep it outside ordinary assets and old world files. Existing
directories with unrelated entries, symlinks or unsafe permissions are
rejected. With the preview stopped, back up that separate directory if
needed; no existing production directory should be given to this launcher.

    cmake -S . -B build/world/native -DWORLD_ENABLE_CF6185D2_LOCAL_GATEWAY=ON
    cmake --build build/world/native --target world_cf6185d2_local_gateway world_cf6185d2_local_save_test
    ctest --test-dir build/world/native -R '^world_cf6185d2_local_save$' --output-on-failure
    preview_save="$(mktemp -d)"
    node tools/candidate/local-gateway.mjs --assets /path/to/cf6185d2 \
      --binary build/world/native/world_cf6185d2_local_gateway --save-dir "$preview_save"

The browser regression uses a new disposable profile and scratch state.
It checks actual native Ready and movement, waits past the disk commit
cadence, abruptly kills the tracked local gateway, and verifies that a
new process on the **same** loopback origin resumes near the saved world
position (not the initial spawn), with stable browser identity. The native
round trip separately checks the exact pre-input saved coordinate. On the restarted process it
separately rejects an empty hello, the old hardcoded fixture identity
and a wrong well-formed random-token namespace with zero profile frames.

    export WORLD_CANDIDATE_ASSETS=/path/to/cf6185d2
    export WORLD_BROWSER=/path/to/chromium
    export WORLD_CANDIDATE_GATEWAY_BINARY="$PWD/build/world/native/world_cf6185d2_local_gateway"
    node --test tests/candidate/local-gateway.test.mjs

## Native game settings (cf6185d2)

The stock checkbox controls use authenticated server settings, even for
local rendering options like Screen shake. Without the full settings message,
the native client displayed those controls but never produced a settings edit.
Once the stock opening handshake has been acknowledged and the lobby is
published, the candidate sends reliable command 75 with the stock default
state. Sending it earlier can insert the client's immediate command-17
revision reply into the opening handshake. Valid command-17 deltas share the
same reliable ACK as equipment and movement; revision metadata is consumed,
not mistaken for a guest preference. The first screen shows original defaults, including damage
numbers on and Hide other petals off, unless the guest previously changed them.

An authenticated guest's explicit booleans are saved to an additive
`cf_preview_settings` table and replayed by stock command 17 after the full
message. It uses the same saved guest identity and survives a browser reload,
a gateway restart, and relogin on the original browser origin. It does not
rewrite the actor, inventory or identity, and rollback can ignore the new table.
Display quality and language still use the browser's original local storage;
language takes effect on restart. No client binary or menu layout changes.

Settings do not add unsupported services: Realm still uses one local
instance, squad matching/invites are unavailable, and pickup remains
inventory-only. Older deployments may hide those controls; this activation
does not introduce new implementations or claims for them. Hide other petals
remains selectable and persistent, but a single-guest preview cannot prove
its visual effect on an actual second player.

`node --test tests/candidate/native-global-settings.browser.test.mjs` exercises
the actual rotated portrait Settings canvas using touch, checks native defaults,
toggles two authoritative preferences, checks local dropdowns, restarts the
gateway against disposable state, then enters the game and changes the native
damage-number checkbox from inside the map. It does not emulate physical Safari.

## Native equipment (cf6185d2)

Dragging a worn petal away releases the copy back to inventory. The pinned
client sends command 61 alone with the worn slot, petal ID and rarity.
For an occupied-slot replacement it sends 61 followed by 36 for the same
slot, so the server verifies the old descriptor and ownership before
changing either. Command 36 by itself fills an empty main or reserve slot.
Dragging between slots sends 59 with both original descriptors (an empty
slot has type 0 and no rarity byte). The server checks both occupants before
swapping either and never creates an owned copy. A stale edit is acknowledged
without changing equipment; refusing a valid removal or swap clogs the reliable
stream and blocks subsequent drags. Owned counts include worn copies and do not change when releasing
one. Equipment and its orbit projection are applied on the same world tick.

For an unlocked width `N`, the client packs its active row into `0..N-1`
and its reserve row into `N..2N-1`. The simulation and v1 save retain a
fixed stride of ten. Native R sends one command 59 per changed pair, and a
number shortcut sends only one. The session translates the indices for
equip, unequip and swap; it repacks field 14 and clears old positions when
a talent changes the width. Nothing changes the underlying petal cooldown.


With the assets, browser and gateway variables above, run:

    node --test tests/candidate/portrait-equipment.browser.test.mjs tests/candidate/native-quick-swap.browser.test.mjs

The test uses a rotated 428×744 mobile Chromium context with the original
touch UI and a disposable Lv200 guest. It removes starter Basics, equips
Fossil and Dust into separate rows, swaps occupied and empty slots and
verifies the changes after restarting the isolated gateway. It does not emulate a physical iPhone or Safari.

## Native talent tree (cf6185d2)

Select or refund talents in the native tree by **holding** a node.
Holding a selected prerequisite also refunds the nodes that depend on it.
A short tap only reveals its description. Use the native Reset button to
refund all points. An equipment-only grant does not earn TP. The
Lv1 actor has zero base TP; Lv200 has 399, not the 993 it would take to
buy all 96 nodes. Normal progression is not replaced by a level grant.
Only the authoritative actor level is used; an unnamed title's temporary
display level does not count. Achievement TP is not enabled here.

On this build, the native menu sends 71 + varuint ID (purchase; parents
first), 8 + varuint ID (refund; descendants first), or 20 (reset, empty).
These differ from the old server. Authenticated, active sessions apply only
complete, contiguous batches at a world tick boundary. Unknown nodes, missing
parents and over-budget selections cannot partially buy a chain. Refunding a
slot also clears locked main/reserve equipment without changing inventory.

The actor's existing v1 save stores the resulting set without a schema change.
A changed live set forces a save before publication. Profile extension 1 is
a 14-byte length-prefixed mask; flower field 17 carries the same 14 bytes
without a length. Both use bit (id mod 8) of byte (id div 8), including an
explicit all-zero mask on reset. Gallery and visited-map tags must still
be deltas from the preceding extension.

After setting the local environment variables above, run:

    node --test tests/candidate/talents.browser.test.mjs

This launches a disposable mobile Chromium context on loopback, enters as
a new test owner, stops that process, applies the scoped level tool to **its
temporary database only**, and uses native touch input to buy Rotation I and
Health II. It verifies the HUD, the client account and flower masks, each
talent price, and the changed maximum health in SQLite. A fresh server
process on the same origin must show the saved choices before the test
refunds Health I with its descendant and resets the rest. This test never
edits the client heap and is not an iOS device test.

### Opt-in full unlock for the named Dev owner

Ordinary guests and the old service are unchanged. With the **Dev** service
stopped, make and verify a separate SQLite backup. Dry-run the exact candidate
file and expected nickname first (inspection is read-only):

    python3 tools/candidate/grant_owner_talents_gallery.py --nickname Dev /private/save/cf6185d2-preview.sqlite3
    python3 tools/candidate/grant_owner_talents_gallery.py --nickname Dev --apply /private/save/cf6185d2-preview.sqlite3

The grant requires the single named Lv200 profile. In one exclusive transaction
it selects the 96 pinned nodes and stores an entitlement bound to the existing
identity digest. It does not write inventory, real kill counters, checkpoints,
position, level, HP, mana, or achievement progress. The resumed world applies
normal talent stat changes and retains the existing health percentage when the
new maximum increases. Refunding or resetting does not revoke the entitlement.
Back up before applying; reverting to the pre-grant state requires the original
save snapshot (simply booting an older binary is not a save rollback).

The private runtime adds 594 preview TP to the existing 399, giving a budget
of 993 and initially 0 unspent points. It sends the allowance after the 14-byte
native profile talent mask, outside achievement data. The launcher derives a
hash-pinned WASM adaptation for persistent previews. The f2636/f921 hooks
reset the allowance on profile change and incorporate it into the native budget.
The f2282 preset switch uses the same allowance. No HTTP
or gameplay command can set this value.

The native Gallery decoder/renderer has 85 mob indices and eight grade bits
(Common through Super). The pinned descriptors yield 72 displayable species and
569 cells; Pharaoh Beetle starts at Super. Hidden objects/segments, NPCs,
removed IDs, and higher rarity grades are not native Gallery entries. Visibility
bits show the entries while each real kill count is passed through unchanged,
including zero. The native browser test verifies every mask against the current
client descriptor flags, checks the unchanged counters and achievement bytes,
then restarts and confirms the saved full tree. Reset restores all 993
spendable TP, including after restarting the preview, without another
grant. The encoded lifecycle regression then buys all 96 nodes again;
ordinary Lv200 accounts still cannot exceed their 399-point budget.

### Native talent presets

The five numbered buttons in the existing talent panel use the original client
UI. Selecting another slot saves the previous allocation as a sparse native
Settings field 26. Client command 68 requests a whole new 14-byte tree; the
server checks defined talents, prerequisites, and authoritative TP before one
simulation update. Settings field 27 remembers the active zero-based slot after
the client sees the authoritative tree. A preset-settings update alone does not
change the actor.

The preview stores these five masks and active selection in an additive,
owner-digest-verified SQLite row. An explicitly saved zero mask is distinct from
an unset slot. Joining again restores the settings and current actor from the
same account; neither the old server nor its save format is touched. Removing
slot talents returns inaccessible petals to their existing owned inventory,
without editing any of the user's other talent presets. The owner entitlement
keeps the 993 TP allowance independently of Node/WASM session restarts, and it
does not grant additional points to ordinary guests.

## Linked equipment presets

The CF Settings field 2 carries twenty petal descriptors, zoom and a
zero-based associated talent preset for each saved gear row. Saving this
description does not mutate the flower or award talent points. The equipment
page and descriptions are private to the authenticated account.

The original L/K request is command 69: a gear index, twenty descriptors, and
a boolean followed by a 14-byte tree when present. The supplied mask is
checked against the associated saved tree, available TP and prerequisites.
Equipment needs owned quantities and must fit the destination tree's slots.
A joined switch can't overwrite an independent talent edit in the same tick.

After the simulator applies a pair, keep its page separately from the talent
selector. The stock renderer initializes the page from the flower byte at
+164 (sparse field 19), including on reconnect. Without this restoration the
native auto-save can silently replace the first preset when returning from
a different page. Older saves without a page keep the original default.
