# 丝之歌联机范本 SSMP 0.5.35 · 本体与源码分析

> 2026-12-24 第二轮。对象是用户提供的 `参考项目mod/Silksong Coop Mod 0.5.35 …zip`。只读/解包到内存和公开源码，没有在游戏里加载或执行此 MOD。本文只抽取对本项目设计有用的结构与结论，不能替代对《忍龙4》自身的逆向验证。

## 1. 版本和来源的确认

- 本地 ZIP：`Silksong Coop Mod 0.5.35 1368 0.5.35 2026-12-22T04-21Z mEcwQ4BfE.zip`，4,712,177 字节，SHA-256 `f6595eca4abda2e938b2abff565d914a3866cb9f36d9bd8efa5de44212d7965e`。
- ZIP 内 `BepInEx/plugins/SSMP/SSMP.dll`：4,003,328 字节，SHA-256 `e4bcfa7176c06e486a70e24268e7738e21f3967d11bb73ba32d870122e892caf`；同包是 BepInEx 5.4.x + SSMP + BouncyCastle。
- 按文件名、发布时间（2026-12-22 04:21Z）、中文功能说明与类名，最吻合的上游是 [Candy-649/SSMP](https://github.com/Candy-649/SSMP) 这个 fork。我克隆了其公开 **v0.5.35 tag** 到 `参考项目/SSMP-Candy-0.5.35`：commit `dcf52b5e2fb92e75943864beb6b272b65117ef3a`，tag 解析一致，许可证 LGPL-2.1（`LICENSE`、README 第 13–14 行）。
- **版本并非逐字节相同**：从官方 release 下载的 `silksong-coop-mod-0.5.35.zip`（保存在 `研究/证据/第三方发布物/`，4,723,066 字节，SHA `48b2caa066315fc1ecb8997a01ddcb189796be3ad22d189d087900a30829eb25`）内 `SSMP.dll` 为 4,004,352 字节、SHA `9c645ee15560e8592cdda68e2d6292559b3b4e5e323d3e6c4f3c153bc1a7ad85`，与用户 ZIP 的 4,003,328 字节相差 1,024 字节。可能是打包/相邻构建差异；我没有反编译到足以逐指令比对的程度。**以下以该 fork 的 v0.5.35 公开源码解释设计，不声称本地二进制的每一条 IL 都等同源码。**
- fork README 第 3–14 行声明：它是在 [Extremelyd1/SSMP](https://github.com/Extremelyd1/SSMP) 基础上“只加双人共享存档”的修改版；不把此 fork 的问题反馈给原作者。原版 SSMP 的 README 第 59–60 行说明原本只选本地存档、不与服务器同步。

## 2. 规模：不是可以“搬过来”的轻量 UI/流程层

在 `参考项目/SSMP-Candy-0.5.35/SSMP/` 中按 `*.cs` 统计（不包含 MMS 服务端、构建/测试等）：

| 范围 | 文件数 | 行数 |
|---|---:|---:|
| SSMP 全部 C# | 621 | 193,679 |
| `Game/Client/BossRoomCoop*.cs` | 16 | 9,466 |
| `Game/Client/Save/CoopSave*.cs` | 103 | 57,022 |
| `Ui/**/*.cs` | 44 | 14,272 |

这是 Unity + BepInEx + Harmony/PlayMaker 的丝之歌专用 MOD，包含大量对场景、FSM、实体、动画、存档、手柄/键盘 UI、房间迁移的处理。行数不是《忍龙4》工期估算，只说明**可借鉴的是分层与设计原则，不是照抄实现规模**。

## 3. UI 层级（借信息结构，不借主菜单入口）

### 3.1 原版/该 fork 的实际做法

- `SSMP/Ui/UiManager.cs` 642–658 行：创建常驻 `SSMP_UI`，Unity `Canvas` 设为 `ScreenSpaceOverlay`，`CanvasScaler` 参考分辨率 1920×1080，按高度匹配并带 GraphicRaycaster。
- 695–720 行：UI 分为“连接界面”和“局内界面”。局内除了聊天框还注册 ping、合作提示等。
- 原版通过主菜单的语言 Hook 添加 “Start Multiplayer” 按钮并进入多人菜单（`UiManager.cs` 581–594、1246–1284 行；README 38–46 行）。**用户明确不需要《忍龙4》这样做**。
- `SSMP/Ui/ConnectInterface.cs` 25、214、850–852 行附近：连接窗口顶部是标题 “M U L T I P L A Y E R”，分为 **Matchmaking（匹配大厅）/ Steam / Direct IP / Settings** 页；Steam 页有 “JOIN FRIEND (INVITE)” 和创建/浏览等入口，匹配页有 Host Lobby、房间 ID 与公共列表。
- `SSMP/Ui/Component/WaitingRoomPanel.cs` 134–260 行：等待房间由标题、状态摘要、最多 6 行玩家列表（名字 + `READY`/`NOT READY` 或中文）、底部按钮组成；底部按进入方式显示 **Invite Friend / Copy ID / Leave / I'm Ready**（就绪按钮可切换为 Cancel Ready）。399–435 行按“只有自己/全员就绪/自己就绪等待对方/还没准备”生成不同的整句状态说明。
- 另有设置/大厅配置/大厅浏览器面板与局内聊天、Ping、Coop 提示。`UiManager.cs` 1428–1464 行：多人大菜单打开时，退出/暂停键返回主菜单，保留手柄导航；这个“整屏替代主菜单”的流程不是用户要的。
- 顶部尺寸/坐标、字体/按钮背景、动态生成的 Toast 类 UI 都是该 fork 自带的源码（可查 `SSMP/Ui/Resources`），并非从游戏原生菜单读出来的。

### 3.2 对《忍龙4》的取法

- **保留的信息层级**：大标题 + 页签（房间 / 加入 / 设置）；等待房间标题 + 一行状态 + 玩家行（名字、主机徽记、准备/加载/同步状态）+ 底部主动作；局内轻提示（等待队友 X/Y、掉线/重同步）。
- **不使用**：主菜单按钮、原版聊天命令体系、Unity Canvas/PlayMaker 代码、默认把离开/暂停等同于返回主菜单。用户要求在《忍龙4》用 **Insert 开启/关闭的进程内联机窗口**，作为常驻游戏之上的独立 UI 层。
- 本地 `ReShade.ini` 的 `KeyOverlay=36` 是 Home 键；`KeyScreenshot=44` 是 PrintScreen，未配置 Insert。ReShade 占用的是 Home，不是 Insert；但仍需核对游戏与 Playable Ayane 自身的按键绑定后才能把 Ins 定为唯一默认热键。

## 4. 存档：该 fork 的“共享存档”实际会改写加入者所选的存档

这是本轮最重要的纠正。`installer/INSTALL.txt` 115–153 行是作者面向玩家的规则说明：

- 115–118 行：多人各自点一次 READY；**所有人都 READY 后才同时打开各自选存档界面**。
- 120–124 行：房主选的是大家一起玩的世界；有人加入后房主的存档自动成为联机存档。加入者选任意存档（含空槽），**先接收房主存档、把所选存档按房主进度对齐，再进入**；对齐前会备份。
- 125–133 行：对齐是**按字段分类合并**而非整文件覆盖：
  - 跟房主：打过的 Boss、遭遇、剧情、NPC 状态、门/机关/捷径/电梯/长椅/钥匙门、任务；
  - 只加不减：能力、升级、部分永久工具/纹章/钥匙/剧情道具/纪念品/地图等；
  - 各归各的：货币/材料/消耗品/装备搭配/商店购买/部分地图和记录；
  - 房主完成而客人没完成的祈愿，客人可领取奖励。
- 134–141 行：对会用过的非联机存档、会回退 Boss 的状态等会再确认；游戏模式要一致；**只在进入时对齐一次**，之后门/机关/Boss 实时同步，拾取物各捡各的。
- 143–153 行：共享存档至少两人才能玩；未齐人/掉线时让玩家在长椅或载入后等待。`/coopsave off` 可把存档转回普通存档。

源码侧印证：

- `SSMP/Game/Client/Save/CoopSave.cs` 28–37 行注释：加入者的存档在载入时取房主的世界（Boss、剧情、祈愿、机关、重要发现），并保留自己的部分物品；每次齐人后备份并与其他人检查，之后保持同步。
- `SSMP/Game/Client/Save/CoopHostSync.cs` 14–19、76–87 行：数据由嵌入式 `coop-host-sync.json` 写明每个字段的合并类型（host / or / max / bits）和物品分类（`HOST`、`ONLY_ADD`、`PERSONAL`、`SESSION`、`UNSURE` 等）。这意味着它需要对丝之歌所有存档字段做持续维护的映射，而不是简单读/写存档。

**结论**：该分支的联机存档并非“客人进度和物品完全保持自己的”。它在加入时把客人所选存档的世界/剧情字段改成房主的样子（并合并部分永久物品）。用户偏好的“进度和物品都用客人自己的、只加入房主世界、不改客人存档”是另一种更强调无副作用的模型，需要单独设计，不能从该 fork 直接得到答案。

## 5. 场景、Boss 与等待逻辑

- 原版 SSMP 的基础模型：场景有 scene host，控制敌人/Boss/战斗推进；其他玩家跟随它。`ArenaCoop.cs` 24–27 行说明 scene host 的游戏负责敌人计数、波次、战斗胜利，其他游戏跟随；如果 scene host 离开，其余场景主机可接手（`OnBecomeSceneHost` 等）。
- `BossRoomCoop.cs` 25–34 行说明：带门的 PlayMaker FSM 房间和多数 Boss 房间中，**房间的启动触发器事件会被扣住，直到所有已连接玩家都进入过它**；到达的人会收到等待提示；门只为实际在房间里的玩家关上；门开启、失败/遭遇记录也同步。90–99 行：等待文案分“正在等队友跟上来……”与“有队友在等你。”
- `BossRoomCoop.cs` 约 513–560 行：对场景对象/FSM 的启动事件、Boss 开战前事件加 Hook，按条件拦截；596–678 行：房间的触发事件被扣住、记录全员到达并提示；719–780 行：门开/关和房间开始事件同步；920–1000 行：收到别人到达、队友等待提示、场景主机开战后客户端跟上。
- 这些函数针对的是丝之歌场景中的 `Boss Scene*`、`Boss Control`、`PlayMakerFSM`、特定事件名（`BG CLOSE`、`BG OPEN` 等，`BossRoomCoop.cs` 40–50、104–109 行）。**《忍龙4》是原生 C++/Platinum Engine，没有这些可直接 Hook 的 PlayMaker 对象名**。能借鉴的是“先到的人被拦住，所有人到齐才由权威端放行”的规则；实现必须找到《忍龙4》自己的遭遇触发、Boss 激活与竞技场门/边界函数。

## 6. 传输与体验的补充观察

- 该 fork 的 `SSMP/Networking/Transport/SteamRelay/` 用 `SteamNetworkingMessages`（如 `SteamRelayMessaging.cs` 678 行 `SendMessageToUser`、705 行 `ReceiveMessagesOnChannel`）走 Steam 中继，不是旧版 `SendP2PPacket`；注释记录了“可靠/不可靠混发导致拼接顺序问题”以及逐秒链路指标/日志的教训。这说明现代 Steam 消息接口可以做真联机，并且**连接质量/丢包/重连要可观测**。我们上一轮建议的 `ISteamNetworkingSockets` 仍是可选实现层；这一轮重点是流程，不因此改选型，编码前可比较 Messages 与 Sockets 的原生 C++ 封装成本。
- `SteamRelayLoopbackChannel.cs` 等文件处理“房主本人不发网络给自己”，回环通道只走本地；这类细节应在 B/C 阶段用两机测试覆盖。
- 续接/回房间、断线后回到主菜单、`/quit` 强制离开等在该 fork 中都有长时间迭代；这些是后续稳健性工作，不是首版必做全部。

## 7. 《忍龙4》存档目录的只读元数据（未读取内容）

为评估“客人的进度/物品是否能与房主世界分开”，我只列了本机目录，不读取或复制任何 `.dat` 内容：

- 路径：`C:\Users\FLAKE\AppData\Local\NINJAGAIDEN4`
- 查询时可见：
  - `SlotData_*.dat` 多个，均为 **110,600 字节**（例如 0–8、50、97–99 等槽位）；最近写入时间集中在 2025-10 至 2026-12-24。
  - `GameData.dat` **266,992 字节**。
  - `SystemData.vdf` **265,704 字节**；`steam_autocloud.vdf`；存在 Steam 云同步记录文件。
- 外部公开资料也把该路径列为 Steam 版存档位置（例如 SteamDB App 2627260 的 User File System：`WinAppDataLocal / NINJAGAIDEN4 / *.dat`；Prima Games 与玩家分享的路径一致）。
- **能说的：** 至少文件层面有多个槽位文件与全局文件；固定槽位大小使“可复制/可重定向到临时槽”的假设值得研究。
- **不能说的：** 槽位里“世界进度/解锁/Boss 记录”与“角色装备/物品/资源”是否分字段存放、是否有加密/哈希校验/Steam Cloud 回写冲突，目前完全未知。只有差分/读写实验才能判断“房主世界 + 客人个人装备、且不写回客人原档”是否需要复杂的字段级合并。
- 本轮没有改任何存档文件，也未对其内容做哈希或解析。

> 第三轮校验备注：上面的修改时间是第二轮开始时的只读快照。第三轮 16:31 后再看，`GameData.dat` 与 `SystemData.vdf` 的写入时间变为 16:23，`steam_autocloud.vdf` 变为 16:22，说明期间有外部游戏活动写了存档（不是我们工具写的）。文件大小仍为 266,992 / 265,704 字节；后续做任何存档实验前必须先让用户停游戏并备份，不要沿用旧时间当作当前状态。
