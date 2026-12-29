# NINJA-GAIDEN-4-coop-mod

**《忍者龙剑传4》（Steam build 22187166）多人联机研究工程**

> **2026-12-29 状态快照 — 最新：`Ng4Coop Unified 0.9.9`（协议 v7）**
> 统一主线：`src/Ng4Coop.Unified/` → `dist/Ng4CoopUnified-0.9.9.zip`
> 同时保留早期 X1–X11 探针 / A-B-C 阶段文档作为历史证据。

## 当前进度（TL;DR）

- **统一主线已经收口**：`src/Ng4Coop.Unified/` 是唯一主工程（不再新建 X12/X13 复制目录）。一个 WINMM.dll 同时包含：39 导出代理、Insert 联机面板、Steam 好友房、SteamNetworkingSockets P2P、P2 运行时。
- **2–4 人 Steam P2P 星型联机**：房主监听 Steam 虚拟端口，最多接 3 名好友；客人从 Steam 大厅自动连接房主。无需公网 IP / 端口映射。
- **P2/P3/P4 本地角色**：B5 transform copy + X6 binder/HP；每人独立槽位；P2 输入/vec 隔离（F7 切 0/1/2/3，默认 2 = X11 风格）；`F9` 单机镜像测试、`F8` 手动生成。
- **0.1.0 已根因修好 X11“吃药菜单约1秒消失”**：`0x60B6C0` (player_item_hud_update) 对 P2..P4 直接 return，P2 不再调 `0xE2E280(HudManager,0)` 关闭 P1 的菜单。原 CE 笔记里那些怀疑已被取代（历史文档保留在 `docs/实机CE调查-2026-12-26.md`）。
- **战斗同步**：`EmBaseImpl` 追踪（0x144790/0x144500/0x13E3F0）、敌人血量/受伤/击杀、Boss 额外血条、F4 敌情雷达；连上真实房间后自动模式 1（血量/击杀双向），F3 可切 0/1/2；F4 雷达。
- **世界/关卡同步（0.9.9 M1, 协议 v7）**：`BlackboardManager::SendSignal` 0xA1D960（244 个调用点的门/开关/升降机/交互点/战区门禁等）可靠双向广播回放；`ProgressCounter`（0xC0A3F0/0xC0A390/0x9A04D0）关卡进度同步；P2 防穿门/卡墙保护。
- **其它已实现**：锁定镜头保护（`block_p2_camera`）、锁定 UI 保护、原版选单门禁 `ui_menu_lock`、客机存档写入保护（`save_guard`）、`WorldGate` 进关自动暂停拉人（F2 可解除）、客机自动进场/配装流程、死亡→观战→5 秒复活（F12 测试）、过场跳过同步、语音库切换、实时换装/配装同步（`F`/配置见源码）。
- **测试**：`tests/native/unified_tests.cpp`、`flow_tests`、`Ng4Coop.LocalPeerSim.exe`；build 里保留编译产物。
- **仍未完成/待验证**：最新 0.9.9 的完整实机验证没有在仓库里留文档；部分高级内容（完整剧情适配、所有模式、非官方 Seori 适配）仍是实验性。不要把它当作稳定的官方联机 mod。

## 最新版本 0.9.9 — 下载与哈希

- `dist/Ng4CoopUnified-0.9.9.zip` — **555,398 B** — SHA-256 `501762F278BBF5B4B180E34CD827D5BB5602C594C40AD774DAAC1FE3402E0FEE`
- 内含 `WINMM.dll` 1,388,032 B — SHA-256 `2DD7026DECD62C3CF6C322A1635764B1CF9C0DC2931F5BE861068F8E23AD2705`
- `dist/Ng4CoopUnified-0.9.9-tools/Ng4Coop.LocalPeerSim.exe` 本地对等模拟器
- 构建信息：`dist/Ng4CoopUnified-0.9.9.build-info.json`

## 快速开始（给想试的人 — 先读风险）

1. 打开自己的 C# MOD 管理器，只启用 **`Ng4CoopUnified-0.9.9.zip`**（淘汰旧的 `ng4-steam-coop` / `ng4-p2-probe-x11`，不要多个 WINMM 同装）；Playable Ayane 等其他 Mod 保持原样。
2. **所有玩家版本一致**（协议 v7；旧版本互不兼容）。
3. 所有人进入游戏、Steam 在线。房主按 **Insert** → 创建房间 → 邀请好友（或复制 Lobby ID）。好友加入后自动建立 Steam P2P。
4. 双方进入同一关卡；0.6.0 起需要双方都真正进入可玩关卡才生成队友（主菜单背景的 Pl0000 不会再被误当队友）。
5. 配置：首次启动会在 `<游戏目录>\Ng4Coop\ng4coop-unified.ini` 生成；F11 热重载。

### 热键速查（0.9.9）

| 键 | 作用 |
|---|---|
| **Insert** | 开关 Steam 好友房 / 联机面板（房主建房自动 P2P 监听；客人自动连房主） |
| **F2** | 世界同步暂停门（WorldGate）开关：请求冻结 / 解除 |
| **F3** | 敌人同步模式循环：`0=纯观察` / `1=血量+击杀双向` / `2=血量+位置` |
| **F4** | 敌情雷达 HUD 开关 |
| **F5** | 本地 UDP 回环测试（和好友联机时保持关闭） |
| **F6** | 驱动模式：输入注入（带动作）↔ 纯坐标平移（对比模式） |
| **F7** | P2 输入隔离模式：`0=关 / 1=只清 flags / 2=flags+vec1 / 3=全清` |
| **F8** | 手动生成 P2（已在场时提示） |
| **F9** | 单机镜像测试（P2 延迟 ~0.2s / 2m 跟随） |
| **F10** | **HUD 保护 toggle**（默认开 = 吃药菜单正常；关 = 对照） |
| **F11** | 热重载 `ng4coop-unified.ini` |
| **F12** | 关卡内模拟死亡→观战→5 秒复活测试 |
| **Home** | 房主 Host Rally（集结队友） |

## Playable Ayane：出处与兼容性（重点）

### 为什么重要：**新增两名可玩角色 → 四人联机可以做到角色不重复**（重点）

**Playable Ayane 为《忍者龙剑传4》增加了两名新的可玩角色（Ayane 与 Seori）。即便没有新招数，这对联机体验也是明确的正面增强：本项目的目标是让「四人联机时四名角色都不重复」成为可能。** 这也是我们把 Playable Ayane 视为最高优先级的共存 / 兼容对象的原因。

> **现状时间戳：2026-12-26。** **Seori 目前还不算正式可玩**：Playable Ayane 2.3.2 本体没有把 Seori 开放为全模式可选；现在的“通用可玩”是本项目维护者**自制**的 `Seori Mode Unlocker 0.1.0 proto` 绕过限制实现的，**不是 2023PerfectDark 的官方 Seori 适配**。剧情/过场/强制角色段仍可能出错。

### 出处

- 名称：**Playable Ayane Overhaul V2.3.2**（“Playable Ayane”）
- 作者：**2023PerfectDark**
- Nexus Mods：https://www.nexusmods.com/ninjagaidenfour/mods/79
- GitHub Releases：https://github.com/2023PerfectDark/NG4-Playable-Ayane-Releases （v2.3.2；核对 snapshot `main` @ `62452f8e65396cc4538a563a86b0dd31e18715ed`）
- 该 GitHub 快照**没有 LICENSE 文件** → 本仓库**不重新分发** Playable Ayane 的 `DINPUT8.dll`、`seori_slot.dat` 或任何素材。
- 角色 Ayane 与《NINJA GAIDEN》权利属于 Koei Tecmo / Team NINJA；本项目与作者、Koei Tecmo 无关联。

### 兼容性事实（已核对）

- **不同入口、互不覆盖**：Playable Ayane 用 `DINPUT8.dll`（v2.3.2 包 6,109,184 B）；本项目用独立 `WINMM.dll` 入口；不改 `DINPUT8.dll`/`seori_slot.dat`。
- **绝不能 hook 0x608730**：Playable Ayane 的 DINPUT8 已把 RVA `0x608730`（`weapon_input_update`）完整替换为 `0x16BF60`。X2–X5 尝试 hook 它 → 崩溃；X6–X11 改用 `0x6AFD70`；Unified 用 0x62D460 / 0x6AFD70 / 0x60B6C0 / 0x613950 / 0x60C650 等，**不碰 0x608730**。
- **同装环境**：X11 及 Unified 的开发/测试环境都装了 Playable Ayane 2.3.2 + Seori 解锁。
- **兼容性等级：实验性同装已观察到，不是“完全兼容已验证”**。未系统验证：全菜单流程、死亡/复活、长战斗、所有 Seori 模式、其它 mod 组合。
- **Seori Mode Unlocker 0.1.0 proto（自制）**：DINPUT8 静态补丁 14 项/137 字节（选人可用性/确认门槛/训练场 g58 等）+ `seori_slot.dat` 14 条待机 MotionList UID 差分；依赖 Playable Ayane 2.3.2 + build 22187166。原理详见 `docs/Seori-Mode-Unlocker-0.1.0-proto-原理与说明.md`；我们**不打包**修改版 DINPUT8 或 seori_slot.dat。

## 目录结构

```
README.md / README.zh-CN.md   本文件（英/中）
LICENSE                         MIT（仅本仓库原创代码/文档）
THIRD_PARTY_NOTICES.md          Playable Ayane/Steamworks 等第三方声明
STATUS.md / CHANGELOG.md        进度快照 / 版本记录
docs/                          全部阶段文档（最新: 统一主线与HUD根因修复-2026-12-28.md、0.6.0路线图 等）
  README.md                    文档索引（先看最新）
evidence/                       静态逆向证据、地图、CE 实测（历史）
notes/                          经验、记忆、工作日志
src/Ng4Coop.Unified/            ★ 唯一主工程（0.9.9）
src/Ng4Coop.Native/             早期框架 + 共用 room backend
src/Ng4P2ProbeX1..X11/          历史探针（已被 Unified 取代）
src/Ng4SpawnB1..N1d/、Ng4DiagA/ 历史分支
scripts/ tests/ packaging/       构建脚本、原生测试、mod 清单
dist/                           全部发布 ZIP（最新: Ng4CoopUnified-0.9.9.zip）
artifacts/                      截图/日志/门测试记录
打包时未收录: build/ 交付/ 参考项目/ 逆向/原始文件/（体积/版权）
```

> `文档/`、`研究/证据/` 是原仓库路径的兼容副本（旧文档相对链接用）；同内容也在 `docs/`、`evidence/`。

## 许可

- **原代码与文档：MIT**（[LICENSE](LICENSE)）
- **第三方**：Playable Ayane（未打包）、Steamworks SDK / steam_api64.dll（Valve）、Koei Tecmo 游戏/IP。详见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。
