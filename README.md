# Legacy combat staging patch

Source-only transport for a separate instance. Base source: d78aca8c94f34aec0c13612a5c60809f665aaff2. Check with `git apply --check legacy-combat-runtime.patch` in a copy of that release, never on a live instance. SHA-256: `3490dc8ec81b477a9f8c574adc71b4b85e076a898e73364d37b66d6fc139a5d1`. Build only `world_host` with `BUILD_TESTING=OFF`. This transport branch is not meant to be merged.
