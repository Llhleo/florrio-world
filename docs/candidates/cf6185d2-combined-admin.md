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
  `GET /admin/preview/status` 与 `POST /admin/preview/admissions/{open,close}`
  转到该独立 loopback 端口，保留路径、浏览器的 Host、Origin、Cookie、
  Sec-Fetch-Site 及 `X-Florr-Instance-CSRF`；不匹配的路径无需加入代理。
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

旧服资料、Tick、主机、玩家、怪物及公告仍按原面板显示。新版目前只提供候选
服务回应、构建识别、单授权玩家限制和访客接入开关；不要把旧服指标、主机
统计、管理动作或者离线单账号写入工具伪装成新版实时接口。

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
暂停/恢复、旧版功能页和退出，覆盖桌面和两种手机宽度。部署联通、真实管理员
入口与实体手机须另外验收。
