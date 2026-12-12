# Florr 私服新版候选：cf6185d2

本分支从香港线上源码 `d78aca8` 派生。它不是香港服的部署分支。当前游戏仍固定为旧客户端 `367f7f58`，本分支不会改现网、存档或默认客户端选择。

## 获取与识别客户端

2026-12-12 北京时间，从 florr.io 公共首页实际观察到
`cf6185d2dc13ee53eb001bc77cf608c2106c6e61`。
公有静态资源可放在未跟踪的工作目录；主仓不收录此版本的原始客户端文件。
```sh
python3 tools/client/fetch.py cf6185d2dc13ee53eb001bc77cf608c2106c6e61 --reference-dir reports/local/client-snapshots
npm run client:candidate -- --snapshot reports/local/client-snapshots/cf6185d2
```
第二条只读、核对 JS/WASM 的 SHA-256，并编译 WASM 声明以对照导入导出，不运行其内容。
`--require-ready` 当前必须失败（退出码 2），哈希比对通过也不等于可以切换。
新版与当前私服客户端的 WASM 声明分别为 363/362 项导入、54/48 项导出；
声明变化仅能证明浏览器适配需要核对，不能反推联机命令布局。

## 能确认的游戏内容

- 化石 ID 119、各稀有度的耐久/护甲/伤害、Tomb 的客户端掉落关联来自指定版本的目录提取。
- 化石仅作为候选数据保存。旧客户端的目录止于 118，不往旧客户端背包、掉落、档案写 119。
- 未明确列出的化石冷却为未知，不套用基础稀有度；客户端 `baseChance` 不是服务器掉率。
- 新版训练木桩、属性说明及其他界面键来自客户端。键名不是已经实装的画面或状态。
- 可确认花瓣/怪物的部分攻击和体质类别。实际倍率、护甲/脆弱的结算位置、特殊攻击例外，以及木桩的完整数值语义，待官服控制变量实测。
- 公开怪物图可以证明轮廓形状。不能证明游戏世界尺度、零朝向、实体推挤和墙体几何使用同一规则。

## 当前已接到哪里

- 最新版客户端在隔离 Chromium 中显示原生游客入口，原生目录函数返回 119 个花瓣，化石 ID 为 119。
- 浏览器点击游客后实际发出的首帧与匿名测试帧逐字节一致，由 C++ 候选解析器接收验证。新版使用独立的协议标识及资源 build，不能继续假设两者相同。候选协议不在生产监听路径。独立下行夹具经原生浏览器验证可发送新身份、含 1,200 格库存的测试档案，以及一个可回执的空快照；这尚未证明 Ready、真实进图和存档迁移。
- 服务端接入 87 种花瓣和 71 种怪物的可证类型。未验证的倍率格保持空；没有新的默认倍率。
- 35 个非圆怪物的轮廓可在开发宿主显式预览，目前只影响符合条件的玩家花瓣命中，不改墙体、实体推挤、投射物和召唤物。开发宿主不应对外提供；现有生产启动路径不会读取此开关。

同一个浏览器测试可让 C++ 对照解析真实首帧，并验证下行夹具：
```sh
cmake --build build/world/native --target world_cf6185d2_hello_test world_cf6185d2_bootstrap_fixture
WORLD_CANDIDATE_ASSETS=reports/local/client-snapshots/cf6185d2 \
WORLD_BROWSER=/path/to/chromium \
WORLD_CANDIDATE_HELLO_BINARY="$PWD/build/world/native/world_cf6185d2_hello_test" \
WORLD_CANDIDATE_BOOTSTRAP_BINARY="$PWD/build/world/native/world_cf6185d2_bootstrap_fixture" \
  node --test tests/candidate/native-preview*.test.mjs
```
该测试不打开公众端口，只运行临时浏览器档案和隔离夹具。

详见[零改动双版本预演](dual-version-preview.md)和[原版玩法逐项验收](cf6185d2-parity-checklist.md)。

## 上线前必须另行通过的门槛

1. 继续在隔离环境使用版本绑定的候选适配；不连接发售商认证、游戏或第三方服务。
2. 双向核对握手、身份/档案、实体全量和增量快照；原生界面能完成游客入场、背包装备、进地图及重连。
3. 在副本或测试档案验证 118 个旧 ID 与真实 119 化石的读写/装备/跨重连，保留旧档案恢复方式。
4. 用测试数据将直伤与毒伤分开验证，并用经过官服对照的倍率和碰撞尺度替换候选配置；缺证据的值不可伪称原版。
5. 独立回归现有账号、装备、传送、面板及手机操作。有新版客户端与本地服务端端到端验证后，才能报作完整候选。
