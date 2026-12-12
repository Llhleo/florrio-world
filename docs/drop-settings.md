# Private-server drop settings

In **管理面板 → 服务器设置 → 基础掉落倍率**, set the number of independent rolls per
loot-table entry. Default: **1**. Existing inventory, ground items, crafted
items, and the TP budget do not change. Saving takes effect on the next kill
across loaded and future maps. Only the authenticated admin service can change
it. Concurrent writes compare the displayed rate before saving; refresh a
stale panel. A high rate affects the entire economy, not just one player.

On each kill, successful rolls of the same petal **and** tier are grouped in
first-success order; misses remain misses. Stacks start at the death position
and ease out to a terrain-constrained polygon (one stack stays at the center).
Nearby eligible ground cards of the same owner, type, and tier can coalesce.
Merging updates the original client's count and native card-flight effect; it
does not claim inventory. A stack that has attempted pickup can no longer merge,
so retries always use the same amount and durable key. A native card holds at
most UINT32_MAX copies; never merge across that limit. Champion Crown's
guaranteed Basic grant scales by quantity. The multiplier does not change who
is credited for a kill.

All integer rates from 1 through UINT32_MAX are supported. Rates above 1024
attempts per entry use a conditional binomial/multinomial draw, with weighted
first-appearance order, preserving independent tier and miss counts in
distribution without billions of RNG iterations on the simulation thread.
Different rates are not expected to share a replay RNG sequence.

Upstream references: [multiplier, 2026-12-10](https://github.com/xcx0902/florrio-world/commit/b90763d7020e51d0fb7aed6c9514fba9eb5b2e34)
and [recorded layout evidence](https://github.com/xcx0902/florrio-world/blob/4e8a8f37496088b3bc6d9960a69bd9b0ae174235/docs/protocol/drop-layout.md).
The timing and distances are upstream reconstruction parameters, not verified
official server constants. The additive private SQLite table `drop_settings`
leaves the guest schema version and old tables unchanged; older private
binaries can ignore it. Do not replace a live guest database with a blank one.
