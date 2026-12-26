# C2 本地测试工具：Solo 开关 + 本地回环 RoomBackend

> 2026-12-24 20:2x。**仍未做 C2-enforce。** 这两个工具用来在没有朋友 / 不依赖 Steam 的情况下，把 FlowDirector 的选角/配装阶段和本地传输验证跑通。

## 1. Solo 测试开关 `NG4COOP_SOLO_TEST=1`

- `FlowDirector::SetSoloTest(true)`：`AllReady()`、`HostChooseMode()`、`HostStart()` 的这些人数门槛在 solo 测试下只需房主一人。
- 只影响本进程的 Flow 规则；默认关闭。普通 Steam 房间仍要求 ≥2 人。
- 顶部徽章显示 `SOLO TEST · 单人流程联调`。
- 快照新增 `solo=` 字段（可往返）。
- Flow 断言：**229 / 229**。

用法（在项目目录，PowerShell）：

```powershell
.\scripts\run-game-local-test.ps1 -Mode solo
```

效果 = 启动真实游戏并带上 `NG4COOP_SOLO_TEST=1`。进入游戏按 Insert → 创建 Steam 好友房间（仍需真实 Steam 登录以建大厅）→ 点“我准备好了” → 房主可选剧情/挑战/训练场 → 可以看到四张角色卡等单人选角流程。

## 2. 本地回环 RoomBackend（无 Steam）

- 环境：`NG4COOP_TRANSPORT=local`（可选 `NG4COOP_LOCAL_PORT`，默认 47777）。
- 不调用 Steam；使用 UDP 环回：房主绑定 `127.0.0.1:47777`，客人 connect 到同一端口。
- 复用 `RoomBackend` 与 FlowDirector 快照；host 权威发 `NG4L1|SNAP|<snapshot>`，客人每 tick 发 `NG4L1|STATE|ready|char|loadout`；房主只应用白名单内、且阶段允许的变化。
- 客人有 pending intent：主机旧快照到达时不会把刚点的准备/角色/配装撤销；等主机快照确认后才清掉 pending。
- 离开：客人发 LEAVE，房主移除 guest；8 秒收不到主机快照时客人也自动退出本地房间。
- 徽章显示 `LOCAL LOOPBACK · 本地测试`，创建按钮写“创建本地回环房间”。

用法（两个 PowerShell 窗口，各启动一个游戏）：

```powershell
.\scripts\run-game-local-test.ps1 -Mode local-host
.\scripts\run-game-local-test.ps1 -Mode local-guest
```

1. 主窗口 Insert → 创建本地回环房间（房间码应为 `127.0.0.1:47777`）
2. 客窗口 Insert → Steam 加入 → 从剪贴板加入房间（粘贴 `127.0.0.1:47777` 或 `47777`）
3. 双方 Ready；房主选剧情→双方选角→确认。

**注意**：两个实例共用同一 Windows 用户的游戏设置/存档。目前只适合停在标题与面板流程；不要选存档、不要进关卡/开始出击。双开的 720P 窗口可行性尚未实测，先试默认窗口。

## 自测结果

- `tests/native/local_room_selftest.cpp`（两 LocalRoomBackend 同进程）：joined=1（mem 2/2）、ready=1、story_sync=1（guest phase 2）、character_sync=1（host/guest phase 3）、guest_left=1，exit 0。
- Flow 229 断言通过；DevHost/SteamProbe 编译通过。
- 未在真实游戏双开中验证本地回环（下一轮用户/代理实测）。

## 最新构建

- ZIP: 412,979 B，SHA-256 `DB14F3594ECB6334E395E79ABE73C39B11550657D0FBD399E0DB3DF8BD92449C`
- WINMM: 1,069,568 B，SHA-256 `A8172C0AD5B4346B4A040DB7AA76F31592B5AB42CC3EDDF128E8F08805A68FFA`
