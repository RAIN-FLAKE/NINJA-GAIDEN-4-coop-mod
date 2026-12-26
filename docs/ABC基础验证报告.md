# A/B/C 基础验证报告 · 2026-12-24

> 阶段：按用户指示先做 **A 受管装载、B Steam 房间探针、C Insert UI/流程原型，以及血杀初步核对**。
> **没有把验证版安装到真实游戏目录，没有修改原管理器、原游戏或原存档；真实游戏集成与两账号实机握手仍待下一步确认。**
> 当前方案背景见 [v3 方案](流程细化与可行性复核-v3.md)，构建入口见 [build-probe.ps1](../scripts/build-probe.ps1)。
>
> **后续实测（2026-12-24 17:47–18:43）**：用户启动 `tools/Ng4Coop.DevHost.exe` 并确认按 Insert 能正常呼出（该目录 `Ng4Coop/ng4coop-dev.log` 有连续 overlay.hidden/shown 记录，证明是独立 UI 宿主，不是游戏内加载）。当时正式管理器尚未支持 `ng4-steam-coop`；我按用户要求请求管理器会话后，对方已移植支持、重建正式管理器（2600/157 自测通过）并导入勾选。18:08 用户应用第一版 WINMM 后游戏打不开：缺 ReShade `dxgi.dll` 需要的 `PlaySoundW`；修复后 18:16 游戏能进入自身初始化并写 WINMM/DINPUT8/ReShade 日志，但又因 `steamclient64.dll` 需要 14 个 mixer/wave WINMM 导出而报 SteamAPI Initialize Error。最终已补到 39 个导出覆盖游戏+D3D/ReShade+DirectStorage+Steam 导入，closure probe 实际链接 32 个导入成功。最终 ZIP `b01ae…` 已进入管理器 catalog（18:23）并被应用。**18:25 用户真机成功进入游戏标题画面，`game\Ng4Coop\ng4coop.log` 记录 `winmm.loaded` / `overlay.shown`，游戏内按 Insert 联机面板成功显示（证据：[18:25 真机画面](../artifacts/gates/real-game/2026-12-24-game-title-insert.jpg)）。** 下一步见 [下一阶段开发计划 v4](下一阶段开发计划-v4.md)；两账号 B、C2 菜单 Hook、D/E 仍未做。

## 1. 产出在哪里

| 位置 | 内容 |
|---|---|
| [dist/Ng4Coop-0.1.0-ABC.zip](../dist/Ng4Coop-0.1.0-ABC.zip) | 可导入管理器的 `ng4mm-mod/1` 清单包：`mod.json` + `modules/winmm-coop-proxy/payload/WINMM.dll` |
| [dist/Ng4Coop-0.1.0-ABC/](../dist/Ng4Coop-0.1.0-ABC/) | 验证版目录：`manager/`（修改后的管理器副本）、`tools/`（UI 宿主与 Steam 探针）、`proxy/WINMM.dll` |
| [src/Ng4Coop.Native/](../src/Ng4Coop.Native/) | C++ 源码：WINMM 代理、UI、FlowDirector、Steam 探针、独立 UI 宿主 |
| [src/Ng4ModManager/](../src/Ng4ModManager/) | 管理器源码**副本**：新增 `ng4-steam-coop` kind 与 `native-proxy`（只允许 WINMM.dll） |
| [tests/native/](../tests/native/) | 160 项状态机/协议断言、LoadProbe（和游戏一样导入 WINMM 三个时间函数） |
| [artifacts/ui-prototype/README.md](../artifacts/ui-prototype/README.md) | 8 张真实 UI 渲染截图与说明 |
| [artifacts/gates/](../artifacts/gates/) | 本轮测试日志：A 探针、UI 冒烟、管理器完整自测、B 宿主阶段 |
| [研究/证据/血杀机制初步核对.md](../研究/证据/血杀机制初步核对.md) | 血杀/灭杀名称与规则核对、静态线索、联机风险与待验证项 |
| [scripts/build-probe.ps1](../scripts/build-probe.ps1) | 哈希/可复现构建脚本：原生测试 → DevHost → WINMM → Steam 探针 → 管理器副本 → 打包 |

所有构建与测试仅在项目目录内运行；程序副本、日志、截图、清单包与验证版 exe/DLL 都在 `多人联机项目/`。原管理器（主工作区 `src/`、`dist/Ng4ModManager-0.2.0/`）没有改；真实游戏目录没有写。

## 2. A 闸门：受管 WINMM 入口

### 2.1 已做

- 新 `WINMM.dll`：导出 `timeBeginPeriod`、`timeEndPeriod`、`timeGetDevCaps`，转调系统 `System32\winmm.dll`；后台线程写日志并加载 Insert 面板（探针测试时用 `NG4COOP_DISABLE_UI=1` 禁用 UI）。
- `DllMain` 只设状态并 `CreateThread`；初始化/日志/UI 在加载器锁外的线程。不导入、不接管、不修改 `DINPUT8.dll`、`dxgi.dll`、Seori 数据。
- 管理器副本新增 `ModKinds.SteamCoop = "ng4-steam-coop"`、`native-proxy` 清单模块校验：
  - `targetPath` **只允许 `WINMM.dll`**，`sourcePath` 必须在包内，`dependencies=[]`（不硬依赖 Playable Ayane，未装/停用 Playable 时仍可单独验证入口），`gameBuild=22187166`；
  - 规划时，当前 108 项之外**只增加一个受管文件**，Owner 为联机 MOD；
  - 目标已有不受账本管理的 `WINMM.dll`（或别的 Owner 的文件）时，规划与 apply 预检都阻止，不覆盖；
  - 停用只删除账本自己的 `WINMM.dll`，DINPUT8 与 seori_slot 还原由既有逻辑处理，不改其字节；
  - UI 卡片/详情区分新 kind，并明确写“基础验证版，不是完整联机 MOD”。

### 2.2 已验证的结果

- **原生三函数转发**（[artifacts/gates/a-probe](../artifacts/gates/a-probe/)）：
  - 同目录放 `WINMM.dll` 后，`LoadProbe.exe` 从该 DLL 导入三个函数；有/无代理输出完全一致：
    `timeGetDevCaps=0 min=1 max=1000000 begin=0 end=0`，退出码均 0。
  - 代理日志记录 `winmm.loaded version=0.1.0-probe` 以及 `winmm.forward timeGetDevCaps value=8`、`timeBeginPeriod value=1`、`timeEndPeriod value=1`。
  - 导出表经 `llvm-objdump -p` 核对恰为 `timeBeginPeriod`、`timeEndPeriod`、`timeGetDevCaps` 三个名字。
- **管理器完整自测**（[artifacts/gates/manager-selftest.log](../artifacts/gates/manager-selftest.log)）：
  - 在原有自测中追加 coop 场景，最终输出 **`ALL SELFTESTS PASSED: 2600 assertions, 157 recorded checks`**（原基线 2034/124 全部仍通过）。
  - coop 断言覆盖：导入识别、不启用时计划无变化、启用后 108→109、应用写入与包载荷逐字节一致、DINPUT8/seori_slot 哈希不变、原 Playable 所有权保留、停用 109→108 且 WINMM 删除、外部未受管 WINMM 计划 blocker、apply 拒绝覆盖且外部文件原样保留、删除外部文件后可重新应用。
  - **这是隔离沙盒（项目内假游戏目录）结果**；没有对真实 `J:\SteamLibrary\...\NINJAGAIDEN4` 应用。

### 2.3 尚待的真实机验证

1. 用验证版管理器副本（`dist/Ng4Coop-0.1.0-ABC/manager/Ng4ModManager.exe`）或你现有管理器把 coop ZIP 导入并应用到真实游戏（需先退出游戏并备份 `.ng4mm/state.json`；也可以由你确认后我来做）；
2. 游戏启动后确认 `WINMM.dll` 由 Windows 实际加载、浏览器式 UI 面板能在游戏窗口前显示、Insert 开关和输入不造成卡顿；
3. 退出后确认 `DINPUT8.log` 仍有 `Playable Seori add-on verified`，关闭 coop 后 `WINMM.dll` 被移除且 108 项不变。
- 未完成这项之前，A 只能称“沙盒/转发探针通过”，不能称“已在游戏内验收”。

**本轮末检（只读）**：真实 `NINJAGAIDEN4` 目录无 `WINMM.dll`；`.ng4mm/state.json` 的 desired/applied 均为 `replace-yakumo, playable-ayane, seori-mode-unlocker`，applied 仍 108 个文件且账本无 WINMM；`DINPUT8.dll` 仍 6,109,184 字节 / SHA-256 `b93c8df338ed5db72a318d07a1ce80d10043d5b516c946b50500127374d77675`。本轮未改变原游戏状态。

## 3. B 闸门：Steam 房间 / 原生邀请 / P2P 握手探针

### 3.1 已实现

- 独立控制台程序 `Ng4Coop.SteamProbe.exe`（不是最终联机 MOD，也不注入游戏），使用项目内 **Steamworks SDK 1.62** 头文件与配套运行库（`SteamNetworkingSockets012` 等接口版本与本机游戏的库对照过）。
- 子命令：
  - `selfcheck`：不初始化 Steam，检查 32 字节握手包编解码。
  - `host [--seconds N] [--port 42424] [--public] [--no-open-invite]`：`SteamAPI_Init` → `ISteamMatchmaking::CreateLobby(friends-only,2)` → 写 Lobby 元数据 → `ISteamNetworkingSockets::CreateListenSocketP2P` → `ISteamFriends::ActivateGameOverlayInviteDialog(lobby)` → 接受连接 → 收 Hello 并回 Welcome。
  - `join <lobby-id> [--seconds N] [--port 42424]`：初始化 → JoinLobby → 取 Lobby Owner → `ConnectP2P` → 发 Hello → 校验 nonce 匹配的 Welcome。
- 握手包校验 magic/version/kind/长度；不使用旧 `SteamNetworking.SendP2PPacket`。

### 3.2 已实测的环境结果（[artifacts/gates/b-probe](../artifacts/gates/b-probe/)）

- `Ng4Coop.SteamProbe.exe selfcheck` → `SELFCHECK_OK protocol=1 packet_bytes=32 role_default=HOST`，退出码 0。
- `host --seconds 4` 实际调用本机 Steam 成功（账号 76561199001248801）：
  - `STAGE steam_init ok`
  - `STAGE lobby_created id=109775244274317571 type=friends`
  - `STAGE listening port=42424`
  - `STAGE invite_overlay_requested; send a Steam friend invite or join lobby ...`
  - 4 秒内无第二账号加入 → `HANDSHAKE_TIMEOUT ... connected=0`，`RESULT FAIL`，退出码 6。**这个超时是无人应答的预期结果，不是崩溃。**
- 这证明：本机 Steam 可用，程序能创建真实好友 Lobby、打开 P2P 监听并调用原生邀请框接口。**不能证明**两个不同账号之间的 P2P 握手、好友接受邀请、连接质量或异常恢复——这些需要第二台机器+第二个 Steam 账号。
- 两机验收命令（把 `Ng4Coop.SteamProbe.exe`、`steam_api64.dll`、`steam_appid.txt` 放同目录）：
  - 主机：`.\Ng4Coop.SteamProbe.exe host --seconds 180`，在 Steam 邀请框邀请好友；如无覆盖层，把日志中的 Lobby ID 发给对方；
  - 客机：`.\Ng4Coop.SteamProbe.exe join <LobbyID> --seconds 90`；
  - 两边都出现 `HANDSHAKE_OK` 且 `RESULT PASS` 才是 B 端到端通过。
- 另有 UI 相关的 `ISteamFriends::ActivateGameOverlayInviteDialog` 调用已执行，但本环境的邀请框是否实际显示、好友列表能否操作，没有人工截图确认；需在两机测试时一并核对。

### 3.3 与最终游戏的边界

WINMM 代理里**尚未接入 Steam 房间**；当前 DLL 的 Insert UI 是本地模拟，不会发网络请求。B 探针验证的是独立原生程序的 API 路径。下一步要把同样逻辑放进游戏进程时，还要解决复用游戏自身已初始化 Steam 的接口版本（本机库 Friends017 vs SDK 头 Friends018 的访问差异）和回调/线程接线，不可直接复制 SDK 探针代码了事。

## 4. C 闸门：Insert UI 原型与流程状态机

### 4.1 已实现的状态机（纯 C++）

- 状态：`RoomWaiting → StoryCharacterSelect → StorySaveSelect → StartAuthorized → Cutscene → WorldGate → InGame`；挑战另有 `ChallengeTypeSelect → ChallengeResumePrompt → ChallengeSaveSelect → ChallengeStageSelect → CharacterPreset → SortieSetup → StartAuthorized`；训练场对应 `TrainingSetup → CharacterPreset → SortieSetup`。
- 已实现的共同规则：
  - 只有房主能选模式/类型/存档/关卡/开始/跳过过场/释放世界；客人试图操作返回错误。
  - 全员 Ready（至少 2 人）前不能选择模式；剧情选角先选好的人停在等待，全员选完才进入房主选档。
  - 挑战“是（从中断数据继续）”明确**不开放**，返回“尚未动态验证，当前原型只开放选否路径”；不会用未确认的行为冒充完成。
  - 全员选角后，才可进入出击设置；`PermissionsFor()` 只有在 `SortieSetup` 阶段才对房主和客人同时 `nativeCharacterSelectLocked=true`；`equipmentEditAllowed=true`；`startAllowed` 仅房主且全员配装确认；未入房/Offline 所有权限位为 false，离开/取消后无残留锁。
  - 修改配装（`MarkLoadoutDirty`）清除该玩家确认，房主开始按钮失效；重新确认后才能开始。
  - 过场：全员过场就绪前房主不能跳过；`storyCutsceneSkipAllowed` 只对房主且在全员就绪后为 true；客人调 `HostLeaveCutscene` 被拒绝；客人结束后仍需统一推进；支持记录“跳过/自然看完”两种结束。
  - 世界门：同步前必须已标记 WorldReady；全员 WorldReady+WorldSynced 前房主不能释放；释放后进入 InGame；房主取消回到 RoomWaiting 并清空本轮所有 Ready/选人/配装状态。
  - 客人在流程中离开 → 回到等待房间、取消本次出发、清锁；房主离开 → 整房结束；客户端不能成为新的房主。
- 原生自测结果：**`NGC4_NATIVE_CHECKS=160 FAILED=0`**（含协议包正反例）。

### 4.2 真实 GDI UI

- `CoopOverlay` 使用纯 Win32/GDI，无 D3D 依赖、无 ReShade `dxgi.dll` 交互；`Insert` 用 `GetAsyncKeyState(VK_INSERT)` 轮询（30 ms 定时器），且只在游戏/窗口前台（同进程/owner）时切换，避免在桌面其他地方按键误开；`Esc` 只隐藏。面板打开时由覆盖窗接收鼠标/键盘（目前是独立顶层窗，未做游戏内输入阻断 Hook）。
- 已生成 8 张真实渲染截图（见 [artifacts/ui-prototype/README.md](../artifacts/ui-prototype/README.md)）：离线首页、等待房间、剧情选档、挑战选角、出击设置、过场、世界门、InGame。图中明确带 “C · UI 原型 · 本地模拟 / 未联网” 标识，不误导为成品。
- **真实窗口操作冒烟测试 PASS**（[artifacts/gates/ui-smoke/ng4coop-dev.log](../artifacts/gates/ui-smoke/ng4coop-dev.log)）：用独立宿主创建窗口，发送真实鼠标消息点击“创建房间 → 准备 → 剧情 → 选角 → 选档 → 模拟过场 → 跳过 → 世界就绪/同步 → 释放 GO”，并用 F1/F2 模拟好友加入、准备、选角、确认、过场就绪、世界就绪/同步；16 个步骤全 ok，最后 `ui.smoke.result PASS`。同时点过隐藏/显示路径。
- **未通过/未覆盖的 UI 项**：
  - 自动冒烟中 `Show/Hide` 走的是 API 调用；尝试注入物理 Insert 时窗口不在前台，未验证成功。**用户随后在独立 DevHost 真实窗口中确认按 Insert 可正常呼出（17:48–17:49 有日志）；但真实游戏进程内的 Insert 尚未测试。**
  - 面板作为顶层覆盖窗在独占全屏下不可见（原型说明中已注明）；需在无边框/窗口模式验证。与游戏内输入阻断、ReShade 共存、原生菜单联动都尚未实现/Hook。
  - `OnAction` 里的挑战/训练场按钮未逐一走真实鼠标冒烟（流程状态机用原生测试覆盖）；截图通过直接构建状态显示。

### 4.3 独立 UI 预览怎样打开

运行 `dist\Ng4Coop-0.1.0-ABC\tools\Ng4Coop.DevHost.exe`（独立模拟窗口，不是实际游戏）。面板会自动显示，`Insert` 切换，`Esc` 只隐藏。操作顺序：点“创建房间” → 可点底部“我准备好了”或直接按 F2 让模拟好友准备（先按 F1 添加模拟好友）→ 全员 READY 后选模式 → 按 F2 让好友完成选角/确认/过场/世界就绪 → 使用界面按钮（开始、房主跳过、释放 GO）。顶部“C · UI 原型 · 本地模拟”和底栏 F1/F2 提示证明这是验证版。

## 5. 血杀初步核对（必须保留的不确定性）

详见 [血杀机制初步核对](../研究/证据/血杀机制初步核对.md)。与本次开发相关的要点：

- 官方“血杀之术”英文是 **Bloodbath Kill**，“乱血杀之术”是 **Bloodbath Slaughter**；**灭杀之术（Obliteration Technique）是另一机制**，部分中文文章混写。Playable Ayane 的 DINPUT8.log 里 340 行 `Obliteration` 是 MOD 探针，不是原版 Bloodbath 证据。
- 公开资料支持：血杀在 Berserk 状态/Bloodraven Form 特定攻击触发，对普通敌人即死；乱血杀为范围即死，能结束 Berserk；强敌/Boss 通常不即死。**“暂停整局”没有被确认**：官方只写秒杀；二手采访的“定格”与“灭却”的描述容易混；`.org` 里有 `BLOOD_KILL_NO_FILTER_SLOW_RATE/TIME`、`Hit_Bloodbath_HitStop_add` 和通用 SlowRateManager/TimeRateSystem 字符串，只能证明存在时间速率/顿帧系统，不能证明血杀是全局暂停或慢动作范围。
- 是否无敌、可取消窗口、对队友/其他玩家是否生效也未确认。
- **联机处理建议（未实现）**：在 E 阶段前增加独立测试——在干净基线（尽量禁用 Playable 等会改招式的 MOD）实机触发 Bloodbath Kill/Slaughter，观察全局时间/敌人 AI/相机/AI 行动/音效/暂停键等；若确认会影响全局时间，联机时主机权威控制激活资格、目标集合与即死，客机不能独立冻结世界。若无法安全同步，首期合作范围不开放血杀或在联机时禁用，而不是冒险各端独立播放即死演出。当前没有实现任何血杀 Hook/同步，也没有声称它已经能兼容联机。

## 6. 总结：过了什么、还差什么

| 项 | 状态 |
|---|---|
| A · 原生转发探针（三函数导出/转发/日志） | **通过（独立探针）** |
| A · 管理器规划/应用/关闭/外部占用保护/与108项隔离 | **通过（沙盒完整自测 2600 断言）** |
| A · 真实游戏启动加载 WINMM + Insert 面板 | **通过（用户真机 18:25 标题画面 + 游戏内 Insert 面板；最终 b01ae…、39 导出全覆盖）** |
| B · 探针自检、Steam 初始化、创建好友大厅、P2P 监听、请求邀请框 | **通过** |
| B · 两个 Steam 账号的好友邀请与 P2P 握手 | **未做，需要第二机/账号** |
| B · 游戏进程内接入 Steam、房间 UI 联网 | **未做**（当前 UI 为本地模拟） |
| C · 状态机/权限/取消清理 160 断言 | **通过** |
| C · 8 状态真实 GDI 截图 + 实际窗口点击/模拟好友冒烟 | **通过** |
| C · 物理 Insert 键在真实前台设备上切换 | **通过（DevHost 17:48–17:49；真实游戏内 18:25 `overlay.shown` + 截图）** |
| C · 原版选角/存档/挑战菜单 Hook 与锁定 | **未做**（本版是 UI/状态机原型） |
| 血杀确认 | **初步核对完成；暂停/无敌等运行时问题未证实，待干净基线动态测试** |

**建议下一步**：你在真实桌面先跑一次 UI 预览（确认 Insert 与视觉）；若愿意，使用 `dist/Ng4Coop-0.1.0-ABC/manager/Ng4ModManager.exe` 对真实游戏做 A 的最小试装（先备份状态、退出游戏；不需要第二账号）。B 的真机邀请/P2P 需要你安排第二个 Steam 账号和另一台机器。通过这两项后再进入原版菜单 Hook、存档隔离实验和 E 阶段战斗/血杀验证；本轮没有越界修改真实游戏。
