# cf6185d2 候选传输编解码

这份实现服务于独立候选版。没有切换 `world_host`、修改线上部署或改变旧版和账户认证。

* 原件 WASM SHA-256：`bdb01c53285ef8b3cf8b70556845f896b289772119faecc5dd513df77a838959`。f3694 初始化 socket +136/+140（TX/RX）。f4636、f5211 处理 opcode 置换，f2486 初始化客户端向的置换，f4673、f5283 生成五字节状态序列，f2509 转换正文。两个方向的初态、置换种子与轮数均独立于 367f7f58。
* `tests/fixtures/cf6185d2-codec.tsv` 来自**同一精确 WASM**的导出表实测，不是 C++ 的输出。四种编码/解码操作各覆盖全部 100 种 opcode、跨 5 字节边界的变长帧和按顺序连续帧。逐字节并逐状态用 C++ 对照；同时证明两版本的数据实际不同。不调用游戏主函数，导入均禁止执行，不触发网络、不读账号或真实游戏数据。
* f3706/f2010 静态确认可靠包外层 5，epoch varuint 后还有第二个明文 varuint（新访客夹具只使用 0）；其后才开始固定 XOR。f3706 用到的 256 个静态字节位于 WASM 线性内存 4393872，摘要 `160ed0c247c246bafd982300300b298d347758992e86521cdab1e0cce7ee83d1`。这是包封装，不是认证。

复测：

```sh
node tools/candidate/cf6185d2-codec-fixture.mjs /path/to/cf6185d2/client.wasm \
  | cmp - tests/fixtures/cf6185d2-codec.tsv
ctest --test-dir build/world/native -R 'world_(cf6185d2_(hello|codec|bootstrap)|wire)$' --output-on-failure
```

## 原生浏览器首包回归

`world_cf6185d2_bootstrap_fixture --bootstrap identity|profile` 只生成固定的本地测试数据，不读取数据库。真实候选客户端在隔离 Chromium 中发送空访客问候，接收并解析服务端身份 55 后，档案仍未加载；收到版本 12 档案 27 后，原生档案就绪，昵称命中，能读出新增 Fossil 库存项（索引 1190，数量 7）及全部库存后的末个进度值（索引 141，值 37）。发错阶段的测试不予通过，原件网络完全不转发。

候选 TLS/公网线路、账户持久化、断线恢复、设置/初始化和地图状态仍需单独验收。这里的就绪是**档案读取成功**，不等于可以进图游玩。

## 空世界帧与首个初始化请求

原版客户端在接收候选档案后反复发送 C→S opcode 1、epoch 1、sequence 1、command 30。f1511 把该记录写成一个字节，所以没有命令自身的 payload；同帧后续记录不能拿旧版解码器猜读。候选辅助函数仅识别首个请求，绝不自动确认后续记录。

f1460 的空世界块长度是 8：零删除数量、两字节跳过、单字节实体前缀、四字节零 terminator；后面还有两个跳过字节、零命令、两个 footer 字节、零 varuint。相较 367f7f58，删除前缀和实体结束后的跳过各增加一字节。

真实候选 Chromium 收到 epoch 1、tick 1、ACK 1 的空世界帧后发出物理回执（opcode 2 / epoch 1 / tick 1），后续重发请求变为 sequence 2 / command 83。没有空世界帧的对照组仍重发 sequence 1 / command 30。因此不仅帧头被读取，初始化请求的 ACK 也被原生客户端应用了。没有读存档、没有公网转发；观察程序只返回固定标记，不记录游戏报文或未知数据。

Ready 的静态发送位点为候选 f1583，命令 104 和一字节状态；与旧构建 f1574 的结构一致，但未在候选浏览器中看到或点击 Ready。空帧不具备地图、实体组件或世界权限，不得当作可玩地图或生产初始化。

## Garden 大厅、Ready 和角色绘制

候选稀疏实体记录使用头 XOR 156、差分字段 XOR1、终结 1。区域字段 50 是 kind/seed；Garden 夹具用 kind 1。视图字段 72/73/80/81/82 分别是状态、镜头 Y、跟随 handle、镜头 X、缩放。大厅帧注册视图并将状态设置为 4，不跟随任何角色。真实 Chromium 绘制原版 Ready。点击后，f1583 发送 C→S command 104，单字节 1；当前合成账号测试位于 sequence 5。在同一连接中，新的世界帧把视图标志清为 0 并跟随玩家。浏览器已经绘制带有独立名字 `CfScene` 的合成角色，原生位置为 (720, 1000)。这不是线上进图或多玩家兼容保证。

Ready 前的 command 83（f1467）是两个单字节标志和三个浏览器环境 C 字符串，环境内容丢弃；command 10（f2021）是有界不透明块、单字节标志、16-bit ZigZag varuint 及 8 字节尾部，均不保存。command 7（f2009）是 buttons varuint、角度/distance f32、控制 u8、zoom f32。解析只越过已确认结构；遇到未知记录停止，不全包搜索 Ready。command 75 的另一路初始化交换仍没有通过客户端回执验证，未接通。
