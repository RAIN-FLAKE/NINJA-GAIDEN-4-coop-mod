# 《忍者龙剑传4》多人联机项目 · 入口

> 最后更新：2026-12-24 19:10（B2 真实 Steam 好友房后端接入 WINMM；C2 原版菜单部分仍未做）
> 当前阶段：**B2 房间层已实现并完成独立自测**；WINMM 里的面板现在通过 Steam 好友房同步成员、准备与面板流程。**C2 原版菜单 Hook/锁定仍未接入**；存档隔离、战斗同步也没有开始。
>
> **最新里程碑**：19:10 完成 [B2 真实 Steam 好友房与 C2 边界](文档/B2真实Steam房间与C2边界.md) —— WINMM 接入真实 Steam 好友房（CreateLobby/JoinLobby/原生邀请/成员/Ready/面板流程同步），独立真实 Steam 自测成功创建好友大厅并验证 owner=SteamID；Flow 206 断言全过。**还没有第二账号验证，也没有在旧的真机启动上复测本题新 WINMM；C2 原版菜单观察与锁定仍未接。** 上轮 18:25 真机成功的是 `b01ae…/fc02…` 旧包；本轮新包是 `1214…/0C2E…`（详见上述文档）。下一步见 [下一阶段开发计划 v4](文档/下一阶段开发计划-v4.md)。
>
> **19:25 进度**：新增 [C2-read 观察器第0步](文档/C2-read观察器-第0步.md) —— 只读 tail `DINPUT8.log` 的已有诊断信号（`c2.observe.*`），不 Hook、不改菜单、不写游戏。这只完成 read 的第一步，**C2-enforce 仍未开始**。当前最新 ZIP `03C6…` / 400,216 B，WINMM `7D8B…` / 1,042,432 B；已再请管理器会话更新 catalog。

## 先看这份

- **[A/B/C 基础验证报告](文档/ABC基础验证报告.md)** ← 已实现什么、实际过了哪些测试、还差哪些真机项、怎么试。
- **[第三轮：流程细化与可行性复核](文档/流程细化与可行性复核-v3.md)** — 按确认取舍、8 张截图与静态侦察定下的流程状态机。
- [第二轮：总体方案](文档/协作流程与可行性方案-v2.md)；[第一轮：装载/网络基础](文档/可行性方案.md)。
- [血杀机制初步核对](研究/证据/血杀机制初步核对.md) — 名称/规则、公开资料与静态线索、尚不能确认的暂停/范围问题。
- [阶段交付目录](dist/Ng4Coop-0.1.0-ABC/)：`manager/` 管理器副本、`tools/` UI 宿主与 Steam 探针、`proxy/WINMM.dll`；可导入包是 [Ng4Coop-0.1.0-ABC.zip](dist/Ng4Coop-0.1.0-ABC.zip)。
- [UI 原型截图说明](artifacts/ui-prototype/README.md) — 8 张真实 GDI 渲染图；[门槛测试日志](artifacts/gates/) — 原生/管理器/UI/Steam 探针记录。

## 当前已经做到的（摘要）

1. **A · 受管 WINMM 入口**：正式管理器已接入 `ng4-steam-coop` / `native-proxy`，完整自测 **2600 断言 / 157 项检查通过**；启用只在 108 项外多一个 WINMM，停用只删它，不改 DINPUT8/seori_slot，外部未受管 WINMM 被阻止且不覆盖。最终 WINMM 导出 **39 个**，覆盖当前游戏/Steam 客户端实际导入的 22 个函数；`winmm_import_closure_probe.exe` 实际链接 32 个导入并成功加载；LoadProbe 有/无代理输出一致，隐式加载时 auto-show 能显示并由 Esc 隐藏。**用户真机：18:25 成功启动到标题画面，Insert 面板在游戏内显示（已确认）。**
2. **B · Steam 探针 + B2 房间层**：独立 `Ng4Coop.SteamProbe.exe` 用 SDK 1.62 的 Matchmaking + Friends + SteamNetworkingSockets012，`selfcheck` 通过，主机模式成功 `steam_init → lobby_created → listening → invite_overlay_requested`。**B2 已把真实 Steam 好友房接进 WINMM 面板**（CreateLobby/JoinLobby/原生邀请/成员/Ready/面板流程同步，走 Steam Lobby 数据通道）；独立真实 Steam 自测通过，**第二账号/两机验证和 WINMM 内真实游戏复测仍待做**。WINMM 里还没接 SteamNetworkingSockets P2P。
3. **C · Insert 面板与流程状态机**：纯 C++ FlowDirector **206 项断言**全过（含快照序列化测试）；`Ng4Coop.DevHost.exe` 独立宿主展示并测试 1040×700 自定义 Win32 面板。8 种状态截图；真实窗口鼠标消息走完“创建房间→选角→选档→过场→跳过→世界门→GO”，加上 F1/F2 模拟好友，冒烟 PASS。**用户真机确认：旧 b01a 包按 Insert 能呼出面板并进入等待房间。** 新 B2 包已接真实 Steam 房，但 **C2 原版菜单 Hook/锁定仍未接**。
4. **血杀初步核对**：官方“血杀之术=Bloodbath Kill / 乱血杀之术=Bloodbath Slaughter”，和“灭杀之术 Obliteration”不同。已有攻略支持普通敌即死、乱血杀范围即死与强敌例外；**整局暂停/全体慢动作尚未证实**。`.org` 有 `BLOOD_KILL_NO_FILTER_SLOW_RATE/TIME`、`Hit_Bloodbath_HitStop_add` 与通用 SlowRateManager/TimeRateSystem 字符串，但不足以下结论。已列为 E 阶段前独立动态验证项；当前没有血杀 Hook/同步。

## 下一步（详细见 [下一阶段开发计划 v4](文档/下一阶段开发计划-v4.md)）

- **B2 · 好友验证**：用第二台电脑/账号按 [B2 验证步骤](文档/B2真实Steam房间与C2边界.md) 测试好友房、成员、Ready 与离开；P2P 握手仍未接入 WINMM。
- **C2 · 原版菜单只读观察 → 锁定（未做）**：先在日志里识别真实选角/选档/挑战/出击/过场状态，再做只在房间内生效的菜单锁与放行。
- **D · 存档隔离/入场门、E · 第二玩家与战斗**：高风险后置，先做 D0 存档只读审计；E 之前必须动态验证血杀是否造成全局时间冻结。
- **回退**：如果只想恢复单机，取消勾选 NG4 Co-op 并应用，管理器会移除其 `WINMM.dll`，其余 108 项保留。独立 UI 预览仍可运行 `tools\Ng4Coop.DevHost.exe`。
- **B 两机**：把 `artifacts\gates\b-probe\` 的同套 exe/dll/appid 拷给第二台机器，一台 `host --seconds 180`，另一台 `join <LobbyID> --seconds 90`；两边 `HANDSHAKE_OK`/`RESULT PASS` 才算通过。
- D（存档/入场门）和 E（真实第二玩家/战斗/Boss 等人齐、血杀验证）尚未开始；等 A/C 真机、B 两机结果后再决定是否投入。构建入口是 [scripts/build-probe.ps1](scripts/build-probe.ps1)。

## 目录

- `src/Ng4Coop.Native/`、`tests/native/`、`scripts/`：C++ 源码、原生测试、构建脚本。
- `src/Ng4ModManager/`：项目内管理器源码副本（原主工作区管理器未改）。
- `dist/Ng4Coop-0.1.0-ABC/`、`dist/Ng4Coop-0.1.0-ABC.zip`、`packaging/ng4coop-0.1.0-abc/`：验证版与清单包源。
- `artifacts/gates/`、`artifacts/ui-prototype/`：测试日志与真实 UI 截图。
- `文档/`、`研究/证据/`、`参考项目/`、`逆向/原始文件/`、`记忆与经验/`、`工作日志.md`：方案、证据、只读参考、主程序分析副本与维护记录。
- `acl-maintenance/`：第一轮 Windows 写入权限修复的备份/报告/撤销脚本，不要随意删除或重放。
