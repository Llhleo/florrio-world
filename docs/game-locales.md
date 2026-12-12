# In-game language (frozen 2026-12-04 client)

The native gear → Game → Language list offers Automatic, English (US), 中文（简体）,
中文 (繁體), Tiếng Việt, Português (Brasil), 日本語 and Русский, in that order. Its
seven dictionaries are already embedded in the pinned WASM. The original picker
saves a regional code in `florrio_lang` and explicitly applies it after restarting
the game. No overlay, extra language choices, replacement dictionaries, remote
translation calls, database migration or admin-panel changes are involved.

On restart the original f1168 chooses the locale and sets `document.documentElement.lang`.
f1421 now uses that effective tag in the existing client-environment language
field instead of blindly using the OS language; no wire format or telemetry
fields were added. The host keeps only a seven-value session enum, not the
environment payload. The native private login notice remains per recipient and
includes the authoritative online count and their own public ID. The pre-game
status/error text, connection retry message and existing `/graphics` page use
the same locale. Player-authored chat, administrator notices and public IDs
are data, and are not translated.

Automatic follows native preference order; unrecognised regional variants
are not guessed. For example, zh-HK alone and pt-PT alone both resolve to
English in the pinned client, while [de-DE, ja-JP] resolves to Japanese. Bare
en, ja, pt and ru work; bare zh and vi do not. Corrupt or missing stored selection
does not overwrite identity or the user's other settings.

`node --test tests/game-locales.test.mjs` covers private string completeness and
fallbacks. After building the native dev host, run `WORLD_BROWSER=/path/to/chrome
node tools/client/game-locales-test.mjs` to select all seven choices through
the real canvas gear menu, restart, verify localized Ready and the server's
one-person chat welcome in the native client, then exercise the translated
graphics page using a disposable database. No production connection is made.
