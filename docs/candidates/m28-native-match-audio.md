# CF native in-match audio boundary

This is a **negative result for the pinned compatible CF client**, not a
diagnosis of 35adb4f sound, a playback feature, or a deployment. The
game uses the pinned Wasm and the existing isolated CF origin adapter.
No original guest account or remote production server was contacted.

## Actual local play

A fresh native guest clicked Ready. The player opened the real in-match
Settings panel and visited its **Game, Graphics, Controls, Credits** tabs;
the native damage-number setting was drawn, but no Audio tab or volume
control appeared. The player used the ordinary mouse to charge the
authored Garden→Desert gate, hold an attack and damage an actual local
authority target (controlled cactus, 100→90 HP, client byte 230/255).
A controlled authoritative death was followed through the native
Continue and Ready buttons to a new life. The original sound probe was
also present before the first guest gesture. The tracked document
included 11 trusted gestures; none used an autoplay-policy override.

Across title/guest, Ready, settings, transfer, combat, death and respawn:
no real-time Web Audio context, decode, playback start or output link;
no media-element playback or media request. The observed game never
built a destination audio graph, so **there is no game PCM stream to
label as a captured silent recording**. The exact CF resource table also
contains zero audio entries and no Audio settings keys. Generic JS support
for audio or an offline capability check is not a game audio producer.

## Calibration and limit

A separate disposable browser page, never the game, received a trusted
click and played a controlled oscillator through a volume node. The
observer sampled finite PCM at the last links to the real-time Web Audio
destination: peak about 0.200 and nonzero RMS at gain 0.2, then zero
peak/RMS after gain was set to zero. No autoplay bypass and no synthetic
tone, BGM or other sound was inserted in the game. This proves the
post-volume waveform probe can discriminate play from zero volume; it
does not assert that a physical speaker was heard. The cloud sandbox
did not permit a temporary PulseAudio socket. An unobserved HTML media
source or PCM path would require separate verification before a positive
sound claim, not a fallback fabricated track.

The newer **35adb4f** ships 257 embedded MP3s which decode in Chromium.
It also contains audio setting strings and sound playback code, unlike
this pinned CF game. Those are not verified in-match events or settings:
normal, supported 35 guest/profile/world integration remains a release
stop. After the genuine entry is available, repeat the same proof with
actual events (contact, chat, death, etc.), verify category/master volume,
zero-volume comparison, persistence after restart, and physical mobile
audio support. No speculative CF server event change is justified.

```sh
WORLD_CANDIDATE_ASSETS=/path/to/cf6185d2 WORLD_BROWSER=/path/to/chromium \
WORLD_CANDIDATE_AUTHORITY_BINARY=/path/to/world_cf6185d2_authority_replay \
node --test tests/candidate/native-match-audio.browser.test.mjs
```
