# B2 真实 Steam 好友房 · 已接入

> 2026-12-24 19:10（本轮代码完成后）。这一轮把 **WINMM 内的 Insert 面板**从“本地 F1/F2 模拟”换成了 **真实 Steam 好友房**，并用真实 Steam 客户端跑通了房主创建／离开。
> **C2 尚未完成**：没有接入原版菜单 Hook、没有锁定任何真实菜单、没有接入存档隔离或战斗。下文把已经做到和尚未做到的分开写。

## 已实现

代码位置：`src/Ng4Coop.Native/src/steam_room.cpp`（后端）与 `overlay.cpp`（房间界面接线）。

- 游戏进程内加载后，异步解析**游戏自己已经加载的** `steam_api64.dll` 的接口；不另起 Steam 进程、不引入第二份 Steam 运行时。WINMM 新增的 4 个 steam_api64 导入只是回调注册函数（已确认游戏自带 DLL 全部导出）。
- 房主 `创建 Steam 好友房间`：`ISteamMatchmaking::CreateLobby(k_ELobbyTypeFriendsOnly, 4)`，异步回调成功后才把 FlowDirector 置入房间。
- 房主 `邀请好友`：设置 Steam rich presence 的 `connect=+connect_lobby <lobby>`，然后调用 Steam 原生好友邀请对话框。
- 好友两条加入路径：
  1. 复制 64 位 Lobby ID → 面板“Steam 加入”页 → “从剪贴板加入房间”；
  2. Steam 邀请/加入请求 → `GameRichPresenceJoinRequested_t` 或启动参数 `+connect_lobby` → 自动 JoinLobby。
  - 两条路径的代码都已接入，但**第二账号实际测试尚未做**（等好友设备）。
- 成员列表、Prepare（准备/取消准备）、FlowDirector 的每一步（模式 / 类型 / 选档 / 选关 / 选角 / 配装确认 / 开始授权等）以 **Steam Lobby 数据**同步：
  - 房主是权威：`ng4flow` 放整个 FlowDirector 快照；房主 Tick 时发现快照变化就 `SetLobbyData`。
  - 客人自己的选择（准备 / 角色 / 配装 dirty 或 confirm）写 Lobby Member Data，房主轮询并调用 FlowDirector 的合法白名单入口后才生效。
  - 非房主玩家看到房主步骤时按钮禁用、操作被楼层守卫拒绝（“这一步由房主操作”）。
- 房主离开：写 `ng4closed=1` 后 `LeaveLobby`；客人发现 `GetLobbyOwner != 原房主` 或 closed 即退出房间并清空 FlowDirector。
- 最多 4 人；快照反序列化做了大小/格式/成员数/重复项验证。离线（未进房）时 FlowDirector 所有权限仍为 false，不锁任何原版菜单。
- 原来的 DevHost F1/F2 本地模拟保留用于单机 UI 回归（仅 `devMode && !backend`），真实 WINMM 模式下已关闭 F1/F2 模拟。

## 验证结果（本轮）

| 验证 | 结果 |
|---|---|
| `flow_tests.exe`（含新增 46 条快照断言） | **206 / 206 通过** |
| `Ng4Coop.DevHost.exe --smoke` | PASS（原 UI/F1/F2/8 状态回归） |
| `Ng4Coop.DevHost.exe --snapshot ...` | 8 张截图生成成功 |
| `LoadProbe.exe`（新 WINMM + 同目录游戏 steam_api64.dll，AUTO_SHOW） | 时间函数/PlaySound 正常，overlay visible=1，Esc hidden=1，exit 0 |
| `winmm_import_closure_probe.exe` | 32 imports 加载成功，exit 0 |
| 独立真实 Steam 房间后端自测 `Ng4Coop.SteamRoomSelfTest.exe` | Steam 初始化 OK；flat SteamID 为正常 `76561199001248801`；创建好友大厅成功 `109775244281279257`（每次测试新 lobby）；`GetLobbyOwner == GetSteamID == FlowDirector.HostId`；退出 0 |
| 新 WINMM 导出数 | 39（未减少） |
| 第二台电脑/第二账号 | **未验证**（没有第二账号） |
| 新 WINMM 在真实游戏启动时 | **本轮未重新启动游戏验证**（前一次 b01a 包的真实游戏启动/Insert 已经成功；本次仅做独立加载和 Steam 自测） |

证据目录：`artifacts/gates/b2-steam-room/`。
新增的实现注意：编译目标 clang 的 Windows 是 GNU/MinGW ABI，而 `steam_api64.dll` 是 MSVC ABI。用 C++ 接口方法直接取 `CSteamID` 返回值会读成垃圾值 / `GetLobbyOwner` 崩溃；现在 `GetSteamID`、`GetLobbyOwner`、`GetLobbyMemberByIndex` 以及 Friends 调用都改走 **flat API（返回 uint64）**，并用真实 Steam 自测验证了正常 SteamID 与 owner 一致。正式游戏若再改动这层，必须保留这个约束。

## C2 边界：这一轮没有完成的部分

- **原版菜单只读观察**：尚未接入。只做了 `.org` 的 RTTI/字符串/引用与运行时模块布局的进一步考察；没有把任何 Hook 写进 WINMM。
- **原版菜单锁/放行**：未接入。`FlowDirector.PermissionsFor()` 的规则仍然只供 UI 原型使用；没有改游戏对象，也没有拦截输入。
- **选角/选档/挑战/出击设置/过场真实事件**：未接；现在面板上的选择和阶段推进是“面板流程同步”，不是从游戏界面读取的。
- **两机 P2P**：本轮房间状态走 Steam Lobby 数据通道，没有把 `SteamNetworkingSockets` 握手接入 WINMM；独立 SteamProbe 仍可做 P2P 探测。
- 因此目前**不要按“真实关卡已经联机”来测试**。现在可以验证的是：真实 Steam 好友房、成员、准备、面板流程在两端同步。

## 好友验证步骤（B2）

1. 两端都通过管理器应用新版 `ng4-steam-coop`；确认游戏目录 WINMM 为本次最终构建。
2. 两端启动游戏进入标题；按 Insert 打开面板，顶部应显示 **Steam 好友房 · B2/C2**，且在房间页有“创建 Steam 好友房间”。
3. 房主：房间 → 创建 Steam 好友房间 → 等待出现房间 ID。可点“邀请好友”打开 Steam 原生邀请，或“复制房间 ID”发给好友。
4. 好友：Insert → 顶部“Steam 加入” → 从剪贴板加入房间。或直接接受 Steam 邀请（走 GameRichPresence 回调）。
5. 双方确认：成员列表出现 Steam 昵称；各自点“我准备好了”，双方应看到同一个已准备状态；房主随后才能选剧情/挑战/训练场，客人端这些按钮应为只读。
6. 测试离开：房主回“等待房间”→离开房间，好友应看到房间关闭；客人离开不应关闭房主房间（应回到等待房间并清空流程）。
7. 如果好友看不到房间/加入失败：先看 `游戏目录\Ng4Coop\ng4coop.log` 的 `steam_room.ready` / `lobby_created` / `guest_joined` 行，以及 `overlay.created` 是否有；Steam 初始化前点“创建”会提示尚未就绪，等几秒再点。

已知这次构建的版本信息：ZIP 397,113 B，SHA-256 `1214FF20D3929D564E6AF672D696D282858BF5BF8CEA74C5F74F7DFB3D13B262`；WINMM 1,037,312 B，SHA-256 `0C2E87B1AA1EDCFBFB456C563BAB96050A572F354B590BD98C44AC5151EDAB86`。旧 b01ae/fc02 是上一轮 18:25 真机成功的那套；这轮构建替换了它。
