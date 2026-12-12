# cf6185d2 native death and Ready

The original pinned Chromium client displays a death modal if its followed
actor receives a sparse status update with layer 6 and zero health. A pause
until the Continue button finishes animating is necessary before clicking
the real control reliably. No killer descriptor is required for the modal.

On the isolated build, the native reliable channel sends Continue command
76 (empty), status command 56 (one byte, 2), and leave command 62 (empty).
A cumulative acknowledgement and a new lobby camera with no followed actor
show the actual Ready control. The same socket then emits command 104 with
payload 1. This is not equivalent to following the corpse or auto-respawning
on death.

The local candidate session requires that observed complete sequence, does
not process movement during the death modal, and removes the old projected
actor only on Continue. A subsequently bound Ready queues the existing world
engine's respawn for the next clock edge. The world validates the active
account, socket, and exact dead life. The new actor has a fresh handle and
body while the destination region remains the same. The legacy server paths
and map data are unchanged.

The controlled native backend test checks the exact status/ack/handle stream
in Garden and runs existing engine death, valid/invalid respawn, protection,
motion and same-life reconnect on the eight enabled map packages. This
does not replace full original-client gameplay on every actual gateway map,
persistent account recovery, or separate HTTPS preview acceptance.
