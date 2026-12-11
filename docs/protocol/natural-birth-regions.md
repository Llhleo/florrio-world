# 自然出生区域与来源（2026-12-11）

**已复现**：私服把地图原生的 `desert` 别名展开成八个等权项，其中有 Fire Baby、Fire Worker、Fire Soldier，任意普通沙漠区即有 3/8 候选来自这三种；反而没有 Desert Centipede。这是服务端的池映射问题，不是客户端显示或游走。已从普通别名移除三种火蚁，补回 Desert Centipede。普通成员之间的权重未实测；仅给较少见、由多节身体组成的沙漠蜈蚣约 2.44% 的头部份额（私服取值，非官方概率）。

实际地图对象的显式种类与权重原样保留。例如 `desert/5/412` 是单列的火兵蚁出生多边形，原图难度 20、密度 50；`fire_ant_burrow` 仍可释放火兵蚁，Ant Hell 的火蚁也不变。这不是全局禁生。证据：[沙漠物种名录](https://florrio.wiki.gg/wiki/Desert)、[Fire Ant Burrow](https://florrio.wiki.gg/wiki/Fire_Ant_Burrow)、[Worker Fire Ant 分布](https://official-florrio.fandom.com/wiki/Worker_Fire_Ant) 与项目内 2026-12-04 地图的原始对象。社区名录没有提供可靠的完整原服权重。

**Super**：对真实地图形状、当地物种池和可用目录档位抽出的普通 Ultra，才有一次独立机会成为同种 Super；已有强制档位、区域上限或缺少 Super 目录项时不得越级。一次出生重试位置时不重抽晋升号码；成功放置还要按最终半径检查位置。原版[更新记录](https://florr.io/static/i18n/en_US/changelog.txt)历史上明确从 Ultra 升 Super，且 Ultra 可在普通物种合规的较低难度区极罕见地出现；因此没有硬性“Ultra 色块外禁止”或移动拴绳。当前准确概率和跨地图冷却不可验证：[专门的 Super 社区条目](https://official-florrio.fandom.com/wiki/Super_and_Unique_Mobs)与[另一社区条目](https://official-florrio.fandom.com/wiki/Rarity)数量不一致，本地暂取每 100 个合格 Ultra 有 1 个晋升的期望值，参考原版历史公告，尽量避免老私服高难区的 Super 数量突然骤降近一个数量级；并不声称仍是现行官服概率，没有新增推测性的全服冷却。

**复查真实目击**：管理员面板列出当前坐标、不可变出生坐标、来源，自然出生另显示地图生成区 ID。可按「自然」「管理员生成」或区域 ID 筛选。其他来源（召唤、行为派生等）不误标为自然。怪物被带离原区域不是错刷；出生记录也不代表玩家最初在同一位置发现它。[社区策略说明](https://florrio.wiki.gg/wiki/Strategy)记录了把 Super 从 Ultra 区引到 Common 区的现象。诊断只保存于实例内存；不会追溯过往实例，亦不修改玩法视野、追击、玩家存档或管理手动生怪。

## 整合版抽样，不是官服实测

用仓库的 `tools/verification/spawn-census.cpp` 分别链接 `0b6070a` 和整合版 `f2e3a63`。9 图、种子 1–24、各实例同一 1536 自然头部上限；统计首个 50ms 自然出生的普通区域头部，不含点/强制、木桩、分节、召唤、管理员。不是击杀重补的长期平均。

| 指标 | 旧版 | 整合版 |
| --- | ---: | ---: |
| 全部自然头部 | 279,027 | 278,898 |
| D45–62.5 Mythic | 40,858 | 45,863 |
| D65 以上 Ultra（不含 Super） | 14,352 | 15,661 |
| 全图 Super | 116 | 153 |
| D70 Super | 36 | 72 |
| D75 Super | 79 | 50 |

这组种子中有 11 个 Super 生于 D45–62.5：它们均来自本地物种池中的 Ultra 候选，不是判定错区。总体 Super 不会被有意压低一个数量级；宗旨是修复出生资格，且不宣称每个难度的旧概率原样不变。实际重补和战斗存活率还会受玩家位置、Luck 和碰撞空间影响。
