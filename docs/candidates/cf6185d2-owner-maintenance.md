# cf6185d2 private-preview maintenance

The native game shell uses matching coordinates for the canvas and its HTML
text entry layer. On touch devices, text input avoids Safari focus zoom; game
gestures can't zoom the browser viewport. Canvas input, keyboard entry, and
viewport orientation changes are covered by the mobile chat browser test.

The persistent preview owner's first visit after this update uses the native
one-time nickname prompt. A name is 3–13 ASCII characters (letters, digits,
hyphen or underscore), with at least three alphanumeric characters and no
adjacent separators. Confirming it returns to the native lobby. A separate
SQLite record stores only the display name; it does not change the existing
account ID, credential, level, map, equipment or progress. Rolling back the
binary leaves the extra record intact.

The native lobby's existing map control shows the four supported main maps:
Garden, Desert, Ocean and Jungle. The lobby row IDs are 0–3, distinct from
the corresponding world resource IDs 1–4. Choosing a row previews that map;
Ready is what enters it. Reconnecting without an explicit different choice
restores the same saved map and position. Existing portals are unchanged;
the unimplemented Hel control is not mislabelled as Ant Hell.

`tools/candidate/grant_owner_equipment.py` is an offline, single-owner preview
operator tool, not a public or in-game admin endpoint. It checks the candidate
database identity and existing guest slot, preserves owner identity, actor,
currently equipped items, gallery and larger stacks, and only tops up the
1,030 server-supported item variants. It doesn't enable client-only items
not in the authoritative catalog. Stop only that preview and back up its
independent save before using it. Run it without `--apply` to check first;
repeat without `--apply` afterwards to check a zero-difference result.

The independent private edge may supply a locally authorized game font. Its
credential, TLS, process manager, private save and owner-specific runtime
configuration do not belong in this repository.
