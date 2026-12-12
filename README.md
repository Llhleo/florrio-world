# Legacy combat staging patch

Source-only transport for a separate instance. This revision removes the detached matchup UI without disabling server combat. Base source: d78aca8c94f34aec0c13612a5c60809f665aaff2. Check with `git apply --check legacy-combat-runtime.patch` in a copy of that release, never on a live instance. SHA-256: `d8f7758423e621b59067ac2dbd24aebc2806cabf154e72dfead44c154c03867a`. Build only `world_host` with `BUILD_TESTING=OFF`. This transport branch is not meant to be merged.
