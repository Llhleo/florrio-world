# Florr cf6185d2 tooltip multipliers

The official browser client version `cf6185d2dc13ee53eb001bc77cf608c2106c6e61`
displays these coefficients. Rows are outgoing damage types; columns are
the body/health type of the target, not the attack type of its retaliation.
Every entry is an official **client tooltip multiplier**; this is not a
reconstruction of the official server's complete damage pipeline.

| Attack / body | Normal | Armored | Tough | Soft |
| --- | ---: | ---: | ---: | ---: |
| Normal | 1.00 | 1.00 | 1.00 | 1.00 |
| Poison | 1.00 | 0.70 | 0.70 | 1.30 |
| Lightning | 1.00 | 1.00 | 1.00 | 1.30 |
| Blunt | 1.00 | 1.30 | 0.70 | 1.00 |
| Pierce | 1.00 | 1.00 | 1.30 | 0.70 |
| Soft | 1.00 | 0.50 | 0.70 | 1.30 |

## Independent static and native checks

```sh
node tools/candidate/combat-type-evidence.mjs /path/to/cf6185d2/client.wasm
```

Pass the hash-matched public asset from an existing verified archive. The tool
does not fetch, start a real game session, or save a modified client. It checks
the exact SHA-256 before examining the asset; a different build is rejected.

1. The static decoder reconstructs 96 bytes of initialized linear memory
   starting at address 4395536. The first two zero bytes are implicit; active
   segment 682 begins at 4395538 (file offset 9979677). The table is 24
   little-endian binary32 values. Nominal 0.7 and 1.3 are their f32 encodings.
2. Native tooltip function 2539 accesses the table from both directions:
   `base + (attack << 4) + (body << 2)`. Its attack branch loops over
   four bodies and its defense branch loops over six attacks. They feed
   the appropriate `DamageDealt` and `DamageTaken` translation strings.
   The verifier actually invokes both native paths using inert host imports
   and disposable memory. A transient observer copies values already loaded
   by the original instructions; all 24 values agree in both directions.
   Enum order comes from the corresponding code branches that supply the
   translated names, not the enum orders used by the private server.

These are two verification methods on the same client snapshot, not two
independent attestations about the live server. No controlled official hit
is part of this fixture. Still unverified: where innate armor, shields,
talents, rarity/effect scaling, poison resistance, duration, rounding and
special-case mechanics belong in server settlement, and whether server
hotfixes override a client display coefficient. In particular, one cannot
apply the direct Iris (Soft) coefficient to its separate Poison payload.
