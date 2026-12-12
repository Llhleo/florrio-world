# Private build: orbit speed and spring calibration

The [upstream recording analysis](https://github.com/xcx0902/florrio-world/blob/d7e46cfb5f97a9923daebfcb9c06bb751926dec7/docs/recording/sewers-physics.md)
samples five synchronized sockets from the original 367f7f58 build, the same client used here.
The [pinned evidence](evidence/sewers-physics.json) includes the capture hash, sample counts,
residuals and twelve moving-owner examples. It supports the 2.5 rad/s free-orbit calibration
and preceding-owner spring endpoint. This is not the original server source. This private
server keeps its own Moon drift/clearance, moving Shell, friendly summons and per-viewer visibility.

The [wire audit](../protocol/orbit-speed-367f7f58.json) and `npm run test:rotation` separately
check that this client's native dial, numeric speed and visible five dots receive the correct
value. Do not substitute build 52618cae's field 13 or player offset 48 for this build's 19/+28.
