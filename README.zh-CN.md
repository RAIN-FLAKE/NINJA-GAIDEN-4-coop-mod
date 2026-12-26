# NINJA-GAIDEN-4-coop-mod

> 《忍者龙剑传4》（Steam 版，build 22187166）的第二玩家 / 多人联机**研究原型**。
> 最后更新：2026-12-26 · **WIP，不是成品联机 mod**。

## 一句话状态

已经做到「在单机关卡里造出第二个可操控角色（P2），并把 P2 的输入从 P1 的共享输入里拆出来」；**真正的网络联机（Steam P2P 同步、战斗同步、存档隔离）还没做**。最新实验版 X11 0.22.0 已知有吃药菜单 UI 的副作用：按住左 Alt 打开吃药菜单后，菜单 UI 约 1 秒后消失（慢动作与选药逻辑还在）。**不要把这个版本当成可发布 mod 使用。**

## Playable Ayane：出处与兼容性（重点）

### 为什么重要：**新增两名可玩角色 → 四人联机可以做到角色不重复**（重点）

**Playable Ayane 为《忍者龙剑传4》增加了两名新的可玩角色（Ayane 与 Seori）。即便没有新招数，这对联机体验也是明确的正面增强：本项目的目标是让「四人联机时四名角色都不重复」成为可能。** 这也是我们把 Playable Ayane 视为最重要的共存 / 兼容对象、优先保证它和本项目的联动的原因。

> **现状时间戳：2026-12-26。️** **Seori 目前还不算正式可玩**：Playable Ayane 2.3.2 本体并没有把 Seori 开放为全模式的可选角色。现在所谓的「通用可玩」，是靠**自制的 `Seori Mode Unlocker 0.1.0 proto`** 绕过 Playable Ayane 的限制实现的（不是 2023PerfectDark 的官方 Seori 适配）。选人后剧情脚本、过场或强制角色段仍可能出错；详见下面的原理与 `docs/Seori-Mode-Unlocker-0.1.0-proto-原理与说明.md`。

### 出处

- 名称：**Playable Ayane Overhaul V2.3.2**（社区常称 “Playable Ayane”）
- 作者：**2023PerfectDark**
- Nexus Mods：[ninjagaidenfour/mods/79](https://www.nexusmods.com/ninjagaidenfour/mods/79)
- GitHub Releases：[2023PerfectDark/NG4-Playable-Ayane-Releases](https://github.com/2023PerfectDark/NG4-Playable-Ayane-Releases) · [v2.3.2](https://github.com/2023PerfectDark/NG4-Playable-Ayane-Releases/releases/tag/v2.3.2)
- 我们做兼容性静态核对时查看的 GitHub 快照：`main` @ `62452f8e65396cc4538a563a86b0dd31e18715ed`（该 GitHub 仓库没有提供 LICENSE 文件，本仓库不重新分发它的任何文件）
- 角色 Ayane 及《忍者龙剑传》相关名称/素材的权利属于 Koei Tecmo / Team NINJA；本仓库与作者、Koei Tecmo 均无关联，也未获其背书。

### 兼容性（已核对的事实与边界）

- **两者走不同的文件入口，互不覆盖**：Playable Ayane 的入口是把 `DINPUT8.dll`（v2.3.2 的包约 6,109,184 字节）放到游戏目录；本项目走的是独立的 `WINMM.dll` 代理入口。**本仓库不修改、不重新打包、不分发 `DINPUT8.dll`、`seori_slot.dat` 或 Playable Ayane 的任何资源。**
- **不能用同一补丁位的 Hook**：Playable Ayane 的 `DINPUT8.dll` 已经把 RVA `0x608730`（`weapon_input_update`）整段替换成自己的 `0x16BF60`。本项目早期（X2–X5）尝试 hook `0x608730` 时游戏崩溃，确认是冲突。**不要 hook 0x608730。** X6–X11 的 hook 点（`0x6AFD70`）是另一个函数。
- **同装测试环境**：X11 0.22.0 是在装有 Playable Ayane 2.3.2（及 Seori 解锁的环境）里运行测试的；P2 的克隆与独立输入实验在这个环境下走到了 X11。
- **兼容性等级：实验性同装已观察到，但不是「完全兼容已验证」。** 具体未验证项包括：全部菜单流程、死亡/复活、锁敌、长流程战斗、Seori 解锁全模式、不同 mod 组合与版本。
- **Seori 解锁器依赖 Playable Ayane 2.3.2**（并涉及 `Assets\seori_slot.dat`）；它和本项目的文件入口也不同。本项目不接管它，详见 `docs/` 与 `evidence/`。
- **Playable Ayane 没有通用的插件加载接口**：它的 `DINPUT8.dll` 只有 12 个导出（`DirectInput8Create` 等以及 Ayane 自己的桥接函数），不导入 Steam API；不能假设可以直接“挂”进它的 DLL。

> 完整第三方声明与参考来源见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。


### Seori Mode Unlocker 0.1.0 proto —— 自制解锁的原理（2026-12-26）

**注意：这是本项目维护者自制的原型，不是 Playable Ayane 作者的官方功能**；依赖 Playable Ayane **2.3.2** + 游戏 build **22187166**。它只解除「可选中」的门槛，不提供完整的 Seori 剧情适配。

- **DINPUT8.dll 静态补丁**：在 Playable Ayane 2.3.2 原版 `DINPUT8.dll`（6,109,184 字节，SHA-256 `d502495c…c7dcc78b`）上做保持长度的静态补丁，**14 项 / 137 个不同字节**（补丁后 SHA-256 `b93c8df3…74d77675`）。
  - A/B：两套选人 UI 里 Seori 行可用性条件的跳转 → NOP
  - D：选人 predicate（index 3 / `ecx==3`）直接返回 true
  - E：确认入口跳过 `g58` 检查
  - C：确认后索引 3 走正常名单查找路径
  - F：普通训练 `BattleSimulation rouge=0` 原会 `xchg [g58],r12b` 清掉 Seori 可用标志 → 7 个 NOP 保留原值
  - G：Seori 专用 `phase=1` 回调后原 `je` 回退出 → 6 个 NOP，忽略布尔返回值进入 phase2
  - H：启动完整性校验期望的 `seori_slot.dat` SHA-256 字符串同步改成修补后哈希，否则启动会被判无效、退回八云
- **待机动作差分（`Assets/seori_slot.dat`）**：原版 14 个待机键都指向 Seori NPC 的原始 idle（手部姿势不对）；`seori-idle-motionmap` 把 14 条 MotionList UID 改为 Ayane 的逐武器待机（约 4 KB 的差分 JSON；基线 278,145,631 字节，不是重写整个 .dat）。
- **管理器形态**：两个模块 —— `dinput8-seori-unlock`（supersede-file，接管 Playable 的 DINPUT8.dll 整文件）和 `seori-idle-motionmap`（delta-supersede-file，对 `seori_slot.dat` 做差分）；启用时 Playable 的这两条自动跳过，其余 102 个文件不变。
- **为什么这里只写文档**：Playable Ayane 的 GitHub 快照**没有 LICENSE 文件** → 默认不能推定可再分发其修改版。本仓库**不包含** Playable 原版或修改后的 `DINPUT8.dll`、`seori_slot.dat`；这里只有自制解锁器的原理说明。

## 项目现状（2026-12-26）

### 已有 / 已自测

- **A · 受管 WINMM 入口**：正式管理器接入 `ng4-steam-coop` / `native-proxy` 模块；完整自测 2600 断言 / 157 项通过；启用只在 108 项外多一个 WINMM，停用只删它；不改 `DINPUT8`/`seori_slot`。真机已确认能启动到标题画面、Insert 面板可显示（旧包）。
- **B · Steam 房间层（B2）**：真实 Steam 好友房（CreateLobby/JoinLobby/邀请/成员/Ready/面板流程）接入 WINMM；独立 Steam 自测通过（**第二账号/两机验证、WINMM 内真实游戏复测仍待做；P2P 握手还没接入**）。
- **C · Insert 面板与流程状态机**：FlowDirector 206 项断言全过；独立 `Ng4Coop.DevHost.exe` 可展示并走完流程状态机；真机旧包按 Insert 能呼出面板。
- **P2 克隆与独立输入探针（X1 → X11）**：
  - X1 0.12.0：在关卡内克隆八云（P2）成功，HP 1/1，input owner=0
  - X6 0.17.1：实体绑定（binder）成功，HP 4000/4000
  - X8–X10：hook `0x6AFD70` 后清 P2 的 flags / analog；**X10 0.21.0 完整独立输入成功**（移动 / 攻击 / 跳跃 / 武器切换都不同步）
  - **X11 0.22.0（最新）**：在 X10 基础上去掉 `[0x60]` 上一帧 copy 的清零，保留 `[0x48]` flags + vec1 清0 → 独立输入仍在；吃药菜单的副作用待修
  - 最新包：`dist/Ng4P2ProbeX11-0.22.0.zip`，DLL SHA256 `C1A4A19B…0F97`，ZIP SHA256 `B10AE518…4214`
- **静态逆向**：玩家对象 / 输入表 / 状态机的大量 RVA 与结论（见 `docs/`、`evidence/`）。

### 当前卡点

- X11 下按住左 Alt 开吃药菜单：约 250ms 菜单可见；约 1050ms 菜单 UI 消失，但慢动作与方向选药逻辑仍在（原本菜单和慢动作应同步结束）。
- 用 CE 读活内存发现：`HudManager+0x718` 的 Item UI 对象状态字段 `+0x1c` 在可见时为 3，消失后回 0；`+0x62` 为 1→0；`HudManager+0x720` 的对象在 UI 消失后仍是 `1c=5 / 62=1`（菜单逻辑仍 active）。**它们是伴随值，不是充分 gate**（写回 3/1 或 HudManager+0x1818=2 都试过，UI 没回来）。
- 更早的 `0x60` 上一帧 copy：实测 547/240 次断点命中全是 writer 0x6AFEAB，没找到 reader；`0xE3A080`（No_Access 显示函数）在菜单期间 0 命中 → 之前“菜单被锁”的 No_Access 线索基本可以放下。

### 未完成

- 修好 X11 的菜单 UI 问题（当前目标）
- Steam P2P 真实同步、第二账号/两机验证、存档隔离、战斗/Boss 同步、血杀验证
- 锁敌（LockOn）、死亡流程、Playable Ayane 全兼容验证
- 任何“可用于正式联机”的承诺

## 目录

- `src/`：全部 C++ / C# 源码（`Ng4Coop.Native`、`Ng4ModManager`、`Ng4P2ProbeX1..X11`、`Ng4SpawnB1..N1d`、`Ng4DiagA` 等）
- `scripts/`、`tests/`：构建脚本与原生测试
- `docs/`：全部中文设计/阶段说明（A/B/C/D 阶段，含各版本 X1–X11 说明）
- `notes/`：`经验.md`、`记忆.md`、`工作日志.md`、`接手状态-2026-12-25.md` 等经验
- `evidence/`：静态逆向证据、地图、CE 实测记录
- `dist/`：历史 ZIP 与 `Ng4Coop-0.1.0-ABC` 验证目录
- `packaging/`：mod 清单包源

> 未收录：15 GB `build/`、1.9 GB `交付/`、`参考项目/`（第三方克隆）、`逆向/原始文件/`（游戏/Payane 原始二进制转储）——以避免版权与大文件问题。

## 复现 / 试玩警告

- 需要 Windows、正版 Steam 版《忍者龙剑传4》（build 22187166）。本仓库**不含游戏本体、不包含 Playable Ayane 的文件**。
- 可导入包：`dist/Ng4Coop-0.1.0-ABC.zip`（早期基础框架）；最新 P2 探针：`dist/Ng4P2ProbeX11-0.22.0.zip`（**仅用于研究，有已知菜单 UI 副作用，且曾出现内存写入实验后卡死/闪退**）
- 试 P2 探针至少要知道：只启用一个探针包 → 进关卡 → 等 2~3 秒让 `x11.override.enabled` → 此时 P2 克隆出现。**请先备份存档/有丢失进度准备。**
- 构建命令范例：`scripts/build-p2-probe-x11.ps1`（详见脚本头部；需要 clang++ 等本地工具链）

## 许可

- **原代码与文档：MIT**（见 [LICENSE](LICENSE)）
- **第三方**：Playable Ayane（不随本仓库分发；出处与兼容性见上）、Steamworks SDK / `steam_api64.dll`（Valve，自有许可）、游戏/IP（Koei Tecmo）。详见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)

**English:** [README.md](README.md) · **进度快照：** [STATUS.md](STATUS.md) · **变更记录：** [CHANGELOG.md](CHANGELOG.md)
