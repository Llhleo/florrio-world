# Experimental mob shapes for petal contacts

**Off by default. Development host only.** Set
`WORLD_PREVIEW_EXPERIMENTAL_PETAL_HITBOXES=1` when using the native
`world_host_dev` binary to try this mode on a disposable local world.
The stock `world_host` ignores the environment variable. No client version,
network fields, database, spawn sizes, or save schema are changed.

## Evidence

[Upstream's 2026-12-07 geometry archive](https://github.com/xcx0902/florrio-world/tree/6db0a16/reference/mob-collisions/2026-12-07)
fits circles and capsules to red outlines in the public Florr collision SVGs.
Comparing hashes for all 84 diagrams around the `cf6185d2` static-client
observation found 82 byte-identical diagrams. The two changed diagrams were
[Square (18)](https://florr.io/mobs/collisions/18.svg) and
[Assembler (75)](https://florr.io/mobs/collisions/75.svg). Each now contains
a center circle plus four rounded side pieces; all ten shapes pass the
archive extractor's independent boundary sampling check (maximum residual
below 0.00188 SVG units). The diagram URLs are mutable, carry no build ID,
and do not expose official server constants.

[The frozen data](../data/collisions/public-mob-diagrams.json) contains the
35 noncircular shapes from this comparison, identified by both mob enum and
client ID. For the 33 byte-matched noncircular diagrams it reuses the
upstream fits; 18 and 75 were refitted from the changed SVG bytes with the
same upstream extractor. For each shape, the unit and source SHA-256 are
recorded. The small runtime table is checked with
`python3 tools/mobs/generate_petal_hitboxes.py --check`.

The preview multiplies the fitted SVG-relative geometry by the private
server's existing mob radius and uses the mob's facing angle (SVG x right,
y down). These assumptions, the exact visual-to-world scale, and changes
by pose or ability are not verified on the official server. An unchanged
diagram does not establish an unchanged hit rule.

## Preview behavior

- The mode is limited to orbiting/attached-flight friendly petals versus
  hostile shaped mobs. ground petals, proximity logic (such as
  auras), player/monster body contact, walls, spawn clearance, movement,
  summons, ranged projectiles, and unlisted targets still use prior logic.
  Map objects retain prior logic even if their type shares an ID.
- Swept broad-phase bounds cover the center trajectory and every possible
  orientation of the compound (not just its start/end boxes). A separate
  index keeps normal visibility and body/projectile searches unchanged.
- Fixed-facing sweeps test exact linear relative movement against fitted
  capsules. Rotation uses shortest-arc interpolation and adaptively tests
  midpoint shapes with a bound on rotational displacement. Extremely
  shallow grazing intervals left unresolved by the bounded subdivision
  conservatively count as contact.
- Geometry only selects whether contact occurs. A union of parts emits one
  logical contact per pair through the existing damage pipeline, retaining
  its intentional hit/recoil policy. Missing shape/orientation falls back
  to the prior swept circle.
