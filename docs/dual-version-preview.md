# 香港服双版本预演（未部署）

两个原生进程不能共用一个 WebSocket 入口，也不能共用 SQLite 存档。
保留旧服 URL、反代、服务、端口和玩家身份不变。将新版作为另一个预览服务，
它有独立进程、发布目录、数据目录和全新的测试存档。独立 HTTPS 主机名
比在旧地址下加路径或端口更稳妥：后两者不能同时分隔浏览器存储、
Cookie 与 Passkey 的 RP 范围。预览只用 host-only Cookie（不设共享父域 Domain），并使用与旧版不同的确切 RP ID 和管理 token，
也不默认把老服玩家档案复制到预览服。

## 只读检查和本地预演

`tools/candidate/coexistence.mjs` 只读 JSON 配置，并拒绝同主机名、
同端口、同服务、重叠目录、目录别名和共用数据库。加 `--verify-files`
时只检查列出的目录、库文件及 SQLite 辅助文件当时的元数据；不读取数据库内容。这不是对挂载、权限或实际服务配置的鉴权，不能据此启动服务。它永远不会启动服务、
编辑代理、配置 DNS 或修改线上状态。配置格式见
`docs/examples/dual-version-plan.json`。其中地址、端口和路径只是例子。

```sh
node tools/candidate/coexistence.mjs docs/examples/dual-version-plan.json
# 本地：传入两个已经编译的 world_host，使用自动端口和一次性数据库。
WORLD_DUAL_LEGACY_BINARY=/path/to/stable/world_host \
WORLD_DUAL_PREVIEW_BINARY=/path/to/candidate/world_host \
  node --test tests/candidate/coexistence.test.mjs
```

本地预演使用两个真实 C++ 宿主验证同机并行。以不同的临时库注册同名
测试账号，确认不会串号；WebSocket 原站许可逐个测试，也拒绝另一服的
Origin；关闭预演进程后，旧服 HTTP、账号和 WebSocket 继续工作。
目前两个宿主在这项预演中均使用旧协议；这证明隔离方式可行，不证明
新版 `cf6185d2` 已能双开游玩。

## 将来获准上线时的顺序

1. 先在本地通过新版游客、双向初始化、档案、进图与重连验收；不得靠缩短
   旧档案、复用旧协议或关闭 Origin 检查强行进入。计划的 `previewStartAllowed`
   当前始终为 false。
2. 在香港做只读容量核查（可用内存、CPU、磁盘、既有峰值与端口）及玩家存档
   备份验证。旧服优先承载，预览先限制人数。容量与计费并不是本地预演结论。
3. 为新版使用独立低权限账户、服务单元和 loopback 监听。保持旧版单元与
   HTTPS 入口不变。预览先只在私有通道测试，确认有余量再配置明确的独立
   HTTPS 虚拟主机；只允许确切预览 Origin 和必要的游戏 WS 路径，绝不公开
   开发/管理路由。确认两个实例存档路径、权限、TLS、账号状态及资源互不干扰。
4. 回退预览时只停预览服务和移除它的入口。不重启或重新绑定旧版，不覆盖
   既有 SQLite。新服默认从零创建测试身份。
