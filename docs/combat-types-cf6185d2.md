# Official client combat labels (cf6185d2)

The public Florr client build `cf6185d2dc13ee53eb001bc77cf608c2106c6e61` exposes
damage and body/health classifications in its catalog. The compatibility
lookup uses the exact displayed rarity row, and only joins content whose
stable ID and SID already exist in the private catalog. It preserves absent
fields instead of treating them as Normal. `HealthRange`, where present,
describes the mob's primary health. Other tooltip fields such as a launched
missile or a summon describe separate objects and do not override that row.

Generate with `python3 tools/catalog/generate_combat_types.py catalog-types.csv`
(or add `--check` to verify). The generated header records the
source CSV hash and the observed official build. The source is the
`catalog-types.csv` from the `Florr-extraction-cf6185d2.zip` evidence package.
The lookup has 87 supported petal IDs and 71 mob IDs. Fossil (119) is
not available through the existing live client's catalog.
Descriptions in the catalog are not evidence for damage coefficients.

- Existing behavior categories (physical/lightning/etc.) are unchanged. The
  new types annotate available direct contact damage; the existing independent
  poison-tick and lightning-chain paths receive their corresponding labels.
- Unknown sources/targets are not assigned guess labels. This intentionally
  excludes unverified player bodies, projectile subtypes and map objects.
  Follow-up packets such as reflected, split and deferred damage are not
  independently typed and scaled a second time.
- No numerical matchup cells are supplied. The default produces the same
  damage as before. Native tests inject synthetic values via an in-process
  test rule, independently check direct and poison damage, and prove that
  the application is not duplicated. No runtime environment, panel, HTTP or
  protocol switch supplies those values. The tested local ordering is not a
  claim about how the official server orders mitigation or effects.
- Until controlled official hits establish each coefficient and armor order,
  do not promote community candidates to live rules. Diagnostics are
  server-internal; this does not add a new indicator to the old client.
