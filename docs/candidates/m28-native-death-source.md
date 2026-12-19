# Native death credit in the m28 CF candidate

CF previously published zero health and the death modal but no known source
on its view entity. The knockout text fell back to “A mysterious entity”
even when the server already knew which mob collided with the flower.

The pinned CF renderer uses sparse view field 83: f1460 dispatches to its
typed source reader f1986, with variant 1 read as a mob descriptor by f871.
That is the CF counterpart of the old renderer's death-source field 65,
not its projectile link. Stock Chromium shows the localized fallback without
the field and “Wasp” when a variant-1 Wasp descriptor is present.

m28 sends a known direct body's existing mob descriptor on the dead player's
own view. A scoped additional source is the wild Super Wasp's ordinary and
special missile: the shot records its real shooter species and rank when
launched, and its queued lethal hit retains that immutable descriptor even
if the shooter or projectile is already gone. No projectile attachment,
viewer owner handle, trajectory, allegiance, HP, reward, or revive rule is
changed. The old mode and unrelated/projectile-less fallbacks stay unchanged.
The change concerns display provenance only, not proof of the official 35
death display.

Continue, explicit quit and rescue clear the prior view descriptor. An
unattributed death still has the original localized fallback. Source
descriptors are neither user-submitted text nor persistent account data.
