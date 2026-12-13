# 同一管理入口：旧版与新版预览

这是可选的控制台组件，不是新游戏部署。接入后仍用现有 HTTPS
`/admin/`、原有管理员登录和原有退出。服务从旧版管理监听器读取现有
页面，只在返回浏览器时附加服务器切换与新版区域，不修改旧服程序或文件。
旧版菜单仍直接访问原 `/admin/api`，不是通过此组件转发。

## 代理边界（仅在明确获准后接入）

绑定本机新的独立端口，现有管理员域名和三个不同的已确认监听端口必须
由部署者指定；示例中的变量不是实际生产地址：

```sh
WORLD_COMBINED_ADMIN_ORIGIN="https://现有管理地址" \
WORLD_COMBINED_ADMIN_LEGACY_PORT="$OLD_ADMIN_LOOPBACK_PORT" \
WORLD_COMBINED_ADMIN_CANDIDATE_PORT="$NEW_GAME_LOOPBACK_PORT" \
WORLD_COMBINED_ADMIN_PORT="$FREE_COMPANION_LOOPBACK_PORT" \
node tools/candidate/combined-admin.mjs
```

- 将 `GET /admin/`、`GET /admin/server-switch.css`、`GET /admin/server-switch.js`、
  /admin/preview/status（GET）、/admin/preview/admissions/{open,close}（POST）、
  /admin/preview/players（GET）、/admin/preview/players/unlock（POST）和
  /admin/preview/control（POST）
  转到该独立 loopback 端口，保留路径、浏览器的 Host、Origin、Cookie、
  Sec-Fetch-Site 及 `X-Florr-Instance-CSRF`、X-Florr-Roster-After，POST 保留 Content-Type、Content-Length 和原始请求体；不匹配的路径无需加入代理。
- **保持原 `/admin/api`、旧游戏、新游戏的全部现有代理路由不动。**
  不暴露候选 `/internal/admin/*`，也不对外公开组件绑定端口。
  先在隔离代理用同样的路径布局试验。如回滚，只恢复 `/admin/` 原来的转发
  并移除上述附加路由；无需停止/重启游戏服或恢复数据库。
- 可选的 `WORLD_COMBINED_ADMIN_CANDIDATE_URL` 必须是已核实的独立 HTTPS
  游戏地址，不得含令牌、查询或片段。不填时面板不猜测链接。
- 给新版私服启动器添加 `--gateway-port` 指定独立的本机候选网关端口，
  不要使用新版的公开转发端口。新版启动器和管理组件读取同一份独立密钥。
  保持现有浏览器管理会话路径作用域。候选操作用独立的
  `FLORR_CANDIDATE_ADMIN_TOKEN`（64 位小写十六进制），从私有环境读取；
  不与旧管理令牌或游戏游客身份共用，也不放在代理配置或页面中。
  候选接入 API 未启用或独立令牌未设置时，面板只读，不提供写入按钮。
  组件不读取候选存档或更改任一游戏的进程。

## 服务识别和权限

新版请求先把单个原有管理员签名会话 Cookie 发给固定的旧端口，验证
只读 `catalog` 是否成功；不复制旧版管理员令牌、不直接读取存档、
不把 Cookie 转交候选端。任何新版变更还必须来自现有管理同源、使用仅该
会话有效的独立防伪值，以固定方法访问固定候选端路径。更换会话后旧防伪值无效。
服务健康只表示对应构建的候选服务回应，不等于在线人数、地图已经可玩或
外部 HTTPS 已验收。暂停/恢复只决策以后是否允许新连接，不踢已连接玩家、
不切换数据库、不应用到旧服，也不等于重启/持久维护开关。

## 新服控制范围

- 名单只显示新服有角色和昵称的账号。后端按稳定的新服公开 ID 每批读取不超过
  100 份存档；页面自动续页，按在线、已解锁、未解锁、待生效过滤，支持昵称或 ID。
  公开多人模式没有旧试用版的固定 8 人 / 128 访客面板上限。解锁仍只作用于
  手动选择的最多 100 个账号，下次登录生效；可同时点满天赋。
- 装备读取两排槽位及库存总数（含已装备），按新服实际目录识别 Fossil 等。
  在线时只读；离线且无待生效批量解锁时才能修改库存、装入开放的槽位或卸下。
  仅输入数量时不改变槽位；不能把总数调到已装备数量以下。修改校验版本、
  槽位和稀有度，库存与存档同一事务提交；死亡、击杀、天赋、身份不被覆盖。
- 各已载入地图展示 Super 数量、实体数量和累计 Tick。怪物可按名称、SID、
  稀有度、来源、位置和出生区筛选；默认收起 Legendary 及以下，可单独设置。
  支持指定地图、种类、稀有度及可选坐标生成；移除一次最多 100 个实体。
  删除校验启动批次、地图、世界实例、槽号、世代和整个选择集。排除已死亡实体、
  玩家召唤物、地图机关和分段身体；分段怪物按头部整组移除。
- 普通满级玩家 TP 可设为 399（自然上限）到 993（全树），与原生客户端可用的
  非负额外点数一致。未满级不额外赠点，已全解锁玩家仍保留全树预算。
  已分配天赋不强制重置。基础掉落倍率为 1 到 2,097,151（新服的单物品计数上限），
  默认 1，已载入和之后打开的地图共用；两项设置用期望旧值防止并发覆盖，
  存在新服主数据库内而非旧服设置中。
- 发送带颜色的公告到新服已入场会话，最多 240 个 UTF-8 字节，冷却 5 秒；
  返回的是排入通知队列的会话数，并非用户已读数。
- 页面不复用旧服主机统计或旧游戏的 Tick 延迟。旧服保留现有原生管理页。
  控制组件必须与相应版本的新服网关一同部署。缺少新服独立密钥、身份失效、
  构建不符或目标不可用时不回退到旧服。

## 验证

```sh
node --test tests/candidate/combined-admin.test.mjs
WORLD_BROWSER=/path/to/chromium \
WORLD_COMBINED_TEST_LEGACY_BINARY=/path/to/old-world-host \
WORLD_CANDIDATE_GATEWAY_BINARY=/path/to/candidate-gateway \
WORLD_CANDIDATE_ASSETS=/path/to/cf6185d2-assets \
WORLD_THROTTLE_IDLE=1 WORLD_ECOLOGY_BUDGET=1536 \
node --test tests/candidate/combined-admin.test.mjs
```

浏览器用临时数据库和独立的测试随机凭据验证原有登录、新旧切换、新版
暂停/恢复、怪物增删、设置、公告、装备表单、旧版功能页和退出，覆盖桌面和两种手机宽度。另有隔离的真实网关与 SQLite 重启测试。部署联通、真实管理员
入口与实体手机须另外验收。
