# Seori Mode Unlocker 0.1.0 proto — 原理与说明（存档副本）

> 该解锁器是**本项目维护者自制的原型**（不是 Playable Ayane 作者 2023PerfectDark 的官方发布）。
> 依赖 Playable Ayane 2.3.2 + build 22187166。当前（2026-12-26）Seori 还不算正式可玩。
> 此文件只是文档存档；本仓库不包含修改版 DINPUT8.dll / seori_slot.dat（Playable Ayane 的 GitHub 快照没有 LICENSE）。
> 原文来自管理器工作区 `mods/seori-mode-unlocker/README.md`。

---

# Seori · 多模式解锁器（原型 v0.1.0 · 训练场修复 + 待机修复 + 校验哈希修复）

**用途**：让 Playable Ayane 2.3.2 自带的 **Seori** 能在普通/故事模式、Challenge 与训练场角色选择中被选中；同时修好首轮实测发现的两个问题：训练场无法真正确认、待机用了 Seori NPC 的原始待机。
**依赖**：必须同时启用 `Playable Ayane Overhaul v2.3.2`；游戏构建必须为 `22187166`。
**定位**：这是社区原型，不是作者的完整 Seori 剧情适配。选中后剧情脚本、过场或强制角色段仍可能出错。

## 本轮改了什么

### 1) DINPUT8.dll（选人门槛 + 普通训练场确认）

在 Playable 的 6,109,184 字节原版（SHA-256 `d502495c…c7dcc78b`）上做保持长度的静态补丁。**14 项补丁、137 个不同字节**。修补后 SHA-256：`b93c8df338ed5db72a318d07a1ce80d10043d5b516c946b50500127374d77675`。

| 组 | 位置（RVA / 文件偏移） | 作用 |
|---|---|---|
| A | `0x3f1d3` 等 4 跳转 / `0x3e5d3` 等 | 角色选择列表 Seori 行的可用性条件：NOP |
| B | `0x104a8a` 等 4 跳转 / `0x103e8a` 等 | 第二套选人 UI 的可用位：NOP |
| D | `0x3fb55` 起 24B / `0x3ef55` | 选人 predicate（`ecx==3`）直接返回 true |
| E | `0x7a771` / `0x79b71` | 确认入口跳过 g58 检查 |
| C | `0x164ec1` 起 23B / `0x1642c1` | 确认后校验：索引 3 走正常名单查找路径 |
| **F（新增）** | `0x45a0d` / `0x44e0d` | 普通训练 `BattleSimulation rouge=0` 原本 `xchg [g58], r12b` 会把 Seori 可用标志清 0；改成 7 个 NOP，保留进入训练前的值 |
| **G（新增）** | `0x7a889` / `0x79c89` | Seori 专用选人 `phase=1` 调用确认回调 `[r15+0x10]` 后原本 `je` 回退出；改成 6 个 NOP（仍保留回调调用及副作用，只忽略布尔返回值进入 phase=2） |
| **H（新增，关键）** | RVA `0x37bf10` / 文件偏移 `0x37ab10` | 把启动完整性校验期望的 `seori_slot.dat` SHA-256 字符串（64 个 ASCII 字符）从原版 `e7b16c7f…` 改成待机修补后的 `9cf648ef…`。不改这里时，DINPUT8 会把修改后的 `seori_slot.dat` 判为无效，启动记录 `Playable Seori unavailable; menu character retained` 并把 g58 写 0，导致 Challenge/训练场都退回八云。 |

精确的原始字节/修补字节在 `source/dinput8-unlock-patches.json`。`tools/verify_payload.py` 会验证修补包中的 DLL **只有**这 14 项、137 个不同字节。H 的证据：DINPUT8 启动校验函数 `0x18012dd30` 分别对 `seori_slot.csv`、`seori_slot.dat` 做 SHA-256 比较（`.csv` = `519b8a1f…`，`.dat` = `e7b16c7f…`）；日志中的 `Playable Seori add-on verified` / `Playable Seori unavailable; menu character retained` 正来自这个校验结果。

### 2) 待机动作（`Assets/seori_slot.dat` 内的 MotionList 差分）

首轮日志显示 Seori 的 `Seori_Player`（以及两个 StoryRyu Prefab）都引用 MotionList `7099056e-c15e35d3-13fa6b8d-840622fa`。它把 **14 个待机键全部指向 `c57c7f4d-ff5d3c9e-c2f2bcbd-309a6177`**；该动作与基础游戏 **PL2200 `pl2200_idle_lp`** 只差 10 个字节，是 Seori NPC 的原始待机，所以手部姿势怪。

本模块把这 14 个 `wpXX_idle_lp` 条目的 16 字节动作 UID 改成 **Ayane 的 MotionList `378f91e2-925216fa-ebc99993-d5dcdd4b`** 对应的逐武器待机（`wp00_idle_lp`→`6792fc29…`、`wp00_nb_idle_lp`→`c7c132ed…` 等，包含 `wp60/wp61`；完整表见 `modules/seori-idle-motionmap/payload/seori-idle-motions.patch.json`）。

- 基线 `Assets/seori_slot.dat`（Playable 原版，278,145,631 字节）：SHA-256 `e7b16c7f2872217df76f335b27feae77211bca6d9a9fb64057aa5ab23b4789e3`
- 修补后同一文件：SHA-256 `9cf648ef08f29a6f4b4dd86f96d1ab87f88fff035a822b4dc287dd4d3607b46b`
- ZIP 里**不放** 265 MB 的整个 `.dat`，只放约 4 KB 的差分规格；管理器在应用暂存时从 Playable 库包读出基线、逐字节校验并打 14 条补丁（`delta-supersede-file` 模块）。
- 本包只改待机 loop 的映射，不替换模型、其他动作或角色槽索引。选 Ayane 是因为 14/14 键完整（八云原版 MotionList 缺 `wp60/wp61` 的 idle，且基础 12 个 ID 会被“替换八云”补丁覆盖）。
- 若以后要改回八云原版：可把 `wp00/wp01/wp20/...` 12 条改指 base `pl0000MotionList` 的对应 ID（`wp60/61` 仍借 Ayane）；同样只改这份 JSON 的 16 字节目标。

## 管理器里的形态

MOD ID `seori-mode-unlocker`、kind `seori-mode-unlocker`，依赖 `playable-ayane 2.3.2`。清单有 **2 个模块**：

1. `dinput8-seori-unlock` — `supersede-file`：接管 Playable 的 `DINPUT8.dll`（6,109,184 字节整文件）。
2. `seori-idle-motionmap` — `delta-supersede-file`：目标 `Assets/seori_slot.dat`，`baseSha256` 为 Playable 原版、`resultSha256` 为修补后的哈希、`resultSize=278145631`。

启用解锁器时 Playable 的 `DINPUT8.dll` 与 `Assets/seori_slot.dat` 两条自动跳过，由解锁器提供；Playable 其余 **102** 个文件不变。总计划仍是 **104 个文件**（Replace 存在时共 108），不新增补丁槽、不写 `@patch_image4`。停用解锁器时，两条自动回到 Playable 原版字节（`PendingWrites=2`）。回滚/漂移/账本与之前相同。

## 第二轮测试顺序（用户实机）

1. 关闭游戏，资源管理器运行 `启动管理器.cmd`。本轮已用新的解锁器 ZIP 重新导入（旧解锁器目录记录被替换）；因为第一轮 108 个文件已经应用，本次只有两个被接管的文件有变化，右侧应显示 **“应用更改 · 2 项”**（约 271 MB）。全新安装整个组合时仍是 104 项 / 约 2.65 GB。
2. 点击应用。会重写 `DINPUT8.dll` 与 `Assets/seori_slot.dat` 两个文件；必须完成后进游戏。**第二轮曾因漏改 H 使游戏显示 `Playable Seori unavailable`，本轮已补上并重新打包。**
3. 测 **训练场 → 更换角色 → 选 Seori → 确认**：应该进入 phase2 并真正 spawn（旧版这里会回弹）。**确认只需按一次，然后等约 1–1.5 秒**；日志中成功样本的 `phase=1 index=3` 到 `player spawn` 间隔约 1.03 秒（选 Ayane 的样本约 1.25 秒）。若在过渡完成前再次确认/移动光标，选择器会被重置回 `phase=0 index=3`，看起来像“直接选 Seori 失败”。对照过的两次成功都只确认了一次；不需要先选 Ayane。成功后可随意挥几次攻击、换一次武器。
4. 测 **待机**：各武器静止时的手部应使用 Ayane 的对应待机；`wp00`（剑/默认）与 `wp60/wp61` 都试一下。移动、攻击、受击正常即过。
5. 若仍不对：退出游戏，在管理器取消勾选 Seori 解锁器 → 应用（会把两个文件都恢复成 Playable 原版）；把最新 `dist\Ng4ModManager-0.2.0\logs` 和游戏目录 `DINPUT8.log` 留下来。

**已知风险**：解锁器是静态字节补丁；G 处的 phase1 确认回调有可能是训练场额外安全校验所必需，我们只忽略返回值，若仍卡在确认表示还有下游门。我们保留了 F 处原版 g58 进入训练路径会执行的后续代码（`0x45a14` 起），可能让 Rouge 专属训练行为进入普通训练；如出现其它异常，请按第 5 步回退并给日志。

## 文件结构与重建

```
mods/seori-mode-unlocker/
  mod.json                                   # 2 个模块：supersede-file + delta-supersede-file
  README.md
  source/DINPUT8.base.dll                    # 固定输入：Playable Ayane 2.3.2 原版（6,109,184B）
  source/dinput8-unlock-patches.json         # 13 项静态字节补丁
  modules/dinput8-seori-unlock/payload/DINPUT8.dll       # 生成物（重建）
  modules/seori-idle-motionmap/payload/seori-idle-motions.patch.json  # 14 条 MotionList UID 补丁（~4KB）
  tools/build_payload.py                     # 验证基线 SHA 并生成修补后 DINPUT8.dll
  tools/build_package.py                     # 打成管理器可导入 ZIP（包含上述两个 payload）
  tools/verify_payload.py                    # 独立验证两个模块的字节差异/哈希
  dist/Seori Mode Unlocker 0.1.0 proto.zip
```

```powershell
python .\mods\seori-mode-unlocker\tools\build_package.py
python .\mods\seori-mode-unlocker\tools\verify_payload.py
```

ZIP：`mods\seori-mode-unlocker\dist\Seori Mode Unlocker 0.1.0 proto.zip`（约 2.0 MB，4 个文件）。`verify_payload.py` 默认从游戏 `.ng4mm/state.json` 的 Playable 库记录找原始 `seori_slot.dat` 进行字节核对；可用环境变量 `NG4_GAME_ROOT` 改游戏根。
