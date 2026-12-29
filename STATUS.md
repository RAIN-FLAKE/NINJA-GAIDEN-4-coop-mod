# STATUS — 2026-12-29

> 最新：**Ng4Coop Unified 0.9.9**（协议 v7）· `dist/Ng4CoopUnified-0.9.9.zip` 555,398 B
> SHA-256 `501762F278BBF5B4B180E34CD827D5BB5602C594C40AD774DAAC1FE3402E0FEE`
> 内含 WINMM.dll 1,388,032 B · SHA-256 `2DD7026DECD62C3CF6C322A1635764B1CF9C0DC2931F5BE861068F8E23AD2705`

## 一句话

统一主线（Ng4Coop.Unified）已经可做 **2–4 人 Steam P2P 联机**（房间 + P2/P3/P4 + 动作/位置/敌人血量/击杀/机关门禁/关卡进度同步），并把 X11 的 1 秒吃药菜单 bug **根因修复**（0x60B6C0 HUD 保护）。

## 2026-12-28 → 29 的里程碑

- **0.1.0**：统一主线收口（Steam 房 + SteamNetworkingSockets P2P + P2 runtime + HUD guard）。
  - 根因：0x60B6C0 对 P2..P4 直接 return；不让 P2 调 0xE2E280(HudManager,0) 关掉 P1 的菜单。文档 `docs/统一主线与HUD根因修复-2026-12-28.md`。
  - F7 输入隔离 0/1/2/3；F8 生成 P2；F9 mirror test；F10 block_p2_hud；F11 config reload。
- **0.2–0.3.x**：热键扩展、驱动模式（input injection）、平滑/帧率。
- **0.4.0**：敌人追踪+受伤钩子+60Hz 平滑；F4 敌情雷达；EnemyBatchPacket/EnemyDamagePacket；unified_tests AOB 唯一性。
- **0.5.0**：**2–4 人 Steam P2P 星型**（P2/P3/P4 槽）；敌血/击杀双向自动模式 1；锁定镜头保护；防无限坠落；F3 三档；F5 本地 UDP 测试。
- **0.6.0**：修真实双机 4 大问题 —— 主菜单不误生成（须双方进关）、世界空间移动/朝向、敌人位置+血量（自动模式2 房主权威/客机伤害回传）、新精简 Insert 面板；协议 v3 / 60Hz。
- **0.7.0–0.9.8**：后续迭代（源码/配置里出现：客机自动进场与配装阶段、死亡→观战→5s 复活 F12、过场跳过同步、`ui_menu_lock`、`save_guard`、`WorldGate`、`block_p2_camera`、`block_p2_lockon_ui`、voice bank/实时换装、WorldSignal/ProgressCounter 等）
- **0.9.9（当前）**：协议 v7；
  - `BlackboardManager::SendSignal` (0xA1D960) 244 处调用点 → 门/开关/升降机/交互点/战区门禁可靠双向广播与回放（thread_local 防回环 + 80ms 去重）
  - `ProgressCounter` (0xC0A3F0/0xC0A390/0x9A04D0) → StageSyncPacket (80B) 同 missionId 追进度
  - P2 防穿门/卡墙：距 >2.5m 且 400ms 仍缩不近 0.5m → 瞬移绕过未开障碍
  - 删除未用常量警告

## 热键（0.9.9）

Insert=联机面板；F2=WorldGate 暂停门开关；F3=敌人同步 0/1/2；F4=敌情雷达；F5=本地UDP；F6=驱动模式；F7=隔离 0/1/2/3；F8=生成 P2；F9=镜像测试；F10=HUD保护；F11=重载 ini；F12=死亡→观战→5s 复活测试；Home=房主 Host Rally。

## 已知限制

- 最新 0.9.9 的完整实机验证未留下文档记录（文档完整记录到 0.6.0）。
- 仍需系统验证：全流程 4 人、所有剧情/过场、Seori 全模式、其它 mod 组合、长战斗。
- Playable Ayane 的改动版 DINPUT8 / seori_slot.dat 未打包（其 GitHub 仓库无 LICENSE）。
- 历史 `docs/实机CE调查-2026-12-26.md` 里的“未解”结论已被 0.1.0 根因修复取代；保留为历史。

## 文档优先阅读

1. `docs/统一主线与HUD根因修复-2026-12-28.md`
2. `docs/多人联机0.6.0更新与路线图.md`
3. `docs/好友联机实测指南-0.5.0.md`
4. `docs/第二步战斗同步-0.4.0说明.md`
5. `THIRD_PARTY_NOTICES.md`（Playable Ayane 出处/兼容性）
