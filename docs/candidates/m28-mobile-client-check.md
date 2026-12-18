# CF mobile client acceptance on a6fcdb6

This is the **compatible cf6185d2** local candidate, tested through the
native canvas, stock game socket, isolated gateway, and disposable saves.
It is not a game test of 35adb4f or a physical iPhone/Safari acceptance.

- **Linux WPE WebKit 26.0**: an iPhone 13 Pro Max-sized, 3x touch context
  used six trusted touches to name a guest, select and enter Desert, and
  exit natively after rotating from 428×744 to 744×428. The same socket
  re-entered playable Garden. This is a real WebKit rendering engine;
  [Playwright WebKit is not branded Apple Safari](https://playwright.dev/docs/browsers#webkit).
- **Chromium touch, same two sizes**: four opposite-direction swipes in
  the two orientations moved the actual followed entity 16 units in the
  commanded direction on the first accepted observation. The four input
  bursts were 149, 136, 87 and 134 ms; Chromium may coalesce moves, and
  the test requires the start, at least one move, and the end to be trusted.
  The late position was stable after release, with the viewport at 1×.
  Landscape Desert Abandon then returned to Garden and Ready on the same
  socket. These are local browser measurements, not a device or network
  latency benchmark.
- **Chromium settings**: Hide other petals enabled, Screen shake
  disabled, quality and language still saved, and in-game damage numbers
  could be switched. The actual SQLite settings bits and reloaded native
  checkboxes matched. Typing in rotated chat did not zoom the viewport.
- **Chromium keyboard R**: the regular five-slot account swaps in the
  correct packed rows; the larger synthetic test swaps Iris and Fossil
  from reserve into active and draws Iris in orbit. SQLite confirmed both
  rows at their durable offsets, and a restart retained the displayed
  loadout. This R test uses actual keyboard input rather than calling the
  game method; it does not assert a physical external keyboard on iPhone.

Do not interpret test-driver timing or a desktop toolbar point as a game
bug. The Lv1 744×428 touch toolbar's red X was visually verified at
approximately CSS (150,19). The desktop and higher-level toolbar place it
after a different set of buttons. The native app, auth, map and
production configuration were not changed for these checks.

## Re-run

Set WORLD_CANDIDATE_ASSETS to the pinned compatible local files and
WORLD_CANDIDATE_GATEWAY_BINARY to the matching project-owned executable.
Set WORLD_BROWSER for Chromium, WORLD_WEBKIT_BROWSER for the local
Playwright WebKit executable. If using a WebKit build not matching the
repository's pinned Playwright, optionally set WORLD_WEBKIT_PLAYWRIGHT
to the absolute path of its matching Playwright index.mjs.
Inputs missing for a suite produce a skip, not an acceptance pass.

```sh
node --test --test-concurrency=1 tests/candidate/native-mobile-controls.browser.test.mjs \
  tests/candidate/mobile-chat.browser.test.mjs \
  tests/candidate/native-global-settings.browser.test.mjs \
  tests/candidate/native-quick-swap.browser.test.mjs
```

35adb4f remains blocked on the ordinary authorized guest→profile→world
entry, regardless of CF results. Neither Hong Kong service was changed.
