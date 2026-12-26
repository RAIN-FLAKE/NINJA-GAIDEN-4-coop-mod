# 忍龙4 MOD 管理器 · v0.2.0（Seori 多模式解锁器）

这是给《忍者龙剑传4》Steam 版做的第一阶段基础管理器，目标不是做第二个通用解压器，而是先把下面三个已经提供的 MOD 正确地组合、安装、恢复，并留下能定位问题的完整日志：

- `绫音替换八云`（mod 123）
- `绫音语音包（八云日语）`（mod 123）
- `Playable Ayane Overhaul V2.3.2 Manual install`（mod 79）
- 新增原型：`Seori · 多模式解锁器 v0.1.0`（依赖 Playable Ayane 2.3.2，模块化 `mod.json` 清单包，详见下文）

界面参考了 Fluffy Mod Manager 的深色骨架（上方游戏标题、中间模组列表、右侧操作栏、底部状态与实时日志）。当前版本已经把三个 MOD 的**共存关系**处理成：`替换八云 + Playable Ayane + 八云日语语音来源`，不是简单按 MOD 名称阻止。

> **当前这台机器上的状态（v0.2.0，第三轮修复已导入）**：第二轮包曾因待机差分改了 `seori_slot.dat` 却没有同步 DINPUT8 的启动完整性校验哈希，游戏日志出现 **`Playable Seori unavailable; menu character retained`**，所有模式都退回八云；你已取消勾选解锁器并恢复。现已补 H（把 DINPUT8 里期望的 `.dat` SHA-256 从原版换成修补后的 `9cf648ef…`）并重新导入、重新勾选。当前已应用 108 = replace 4 + Playable 104（原版 DINPUT8 与 seori_slot.dat）；待应用仍 **2 项**（`DINPUT8.dll` 与 `Assets\seori_slot.dat`，约 271 MB）。打开管理器应看到 Seori 解锁器“待应用”，右侧 **“应用更改 · 2 项”**。

## 一分钟开始测试

1. **用 Windows 资源管理器**打开工作区根目录，双击 **`启动管理器.cmd`**。便携发布目录是 `dist\Ng4ModManager-0.2.0\`：**`Ng4ModManager.exe` 与 `mods\` 同层**，`mods\` 里直接放四个可导入 ZIP（三个原始包 + Seori 多模式解锁器）；整个目录可单独复制分发（需要本机已安装的 .NET 10 Desktop Runtime，游戏目录由管理器自动探测/选择）。
   **不要在本聊天窗口里点文件卡片直接启动管理器。** 从聊天环境启动的进程可能继承受限沙盒，无法写入 `J:\SteamLibrary\...\NINJAGAIDEN4\.ng4mm`，会报 “Access to the path ... state.json.tmp-... is denied”。用资源管理器双击启动才拥有正常写权限。
2. 当前三个项目已勾选：替换八云、Playable Ayane、Seori 多模式解锁器（更新后的解锁器待应用）；语音包不勾选。勾选状态保存在管理器状态里，关闭再打开仍会保留。对一个全新游戏库，exe 同级的 `mods\` 会在第一次启动时自动扫描导入。
3. **确认游戏已经完全退出**，点击 **应用更改**。管理器会：
   - 把待应用文件先流式写到 `.ng4mm/journal/<事务>/stage-*.bin` 并计算 SHA-256（本轮只有 2 个）；
   - 为将被覆盖的原文件建立快照；
   - 完整计划包含 `@patch_image2.*`（替换八云）、`@patch_image3.*`（碰撞覆盖）、Playable 的 102 个普通文件（含 `Assets\AssetDatabase.dat` 等），以及 Seori 解锁器接管并修补的 `DINPUT8.dll` 与 `Assets\seori_slot.dat`；本轮只写其中不同的 2 个文件，其余已应用文件不变；
   - 默认让八云日语语音来自 **Playable 内置版本**，不会写入两份同名银行；
   - 写入前准备事务日志，异常时自动回滚。整个过程不会改写 `Assets\@image0.dat`。
4. 应用成功后启动游戏，按下面的“测试清单”检查实际效果。
5. 测试结束、完全退出游戏后，可点 **恢复原始文件**，把所有由管理器写入/覆盖的文件还原。

如果启动时仍提示 `state.json.tmp-... is denied`，请确认是在资源管理器里双击 `.cmd`，并检查 `.ng4mm` 目录是否能被当前 Windows 用户写入（它与游戏目录继承相同权限）；把弹窗内容和管理器根目录（exe 所在目录）的 `logs\latest-session.json` 对应日志保留下来。

> 第一次应用预计要复制/校验约 3.3 GB，视磁盘速度需要几十秒。进度会显示在左下角状态栏与右侧“实时日志”里；应用、恢复、导入期间关闭窗口会被拦截，避免日志和事务写到一半。

## 四个 MOD 在当前版本中如何处理

### 1. 替换八云：补丁槽 + 独立碰撞覆盖

包里的 `Apply_PL0000_Collision.bat` **不会被执行**，`Assets\@image0.dat` / `@image0.csv` **不会改写**。

管理器把替换八云的 `@patch_image2.*` 放到当前已有的 `0、1` 补丁槽之后：

- `Assets\@patch_image2.dat` / `.csv`：原包 3,430 个既有资产覆盖；
- `Assets\@patch_image3.dat` / `.csv`：由管理器生成的小型碰撞覆盖包，包含原批处理的 56 条碰撞参数对应的 5,616 字节目标块。

补丁槽编号根据游戏目录里已有外部补丁动态计算，要求外部槽位 `0..K` 连续；管理器自己的槽位紧随其后。停止/卸载时只删除自己账本里的槽位。

**仍需实机确认的假设**：补丁文件覆盖基础资产 ID 的加载机制已经在游戏的现有 `@patch_image0/1` 中确认（覆盖大量基础资产），但“碰撞资产通过新补丁槽覆盖是否在运行时生效”需要用本版本的真实测试来确认。若游戏仍然飘带、异常或没有碰撞变化，请保留日志，不要重复试很多次；可以先恢复原始文件。

### 2. 八云日语语音：同目标择一来源

Playable 自带的 `Assets/Sounds/Japanese/3874080089.bnk` 是 6,104,415 字节的高规格版本；独立语音包是 715,165 字节的版本。二者是同一个银行/事件集（同一银行 ID、261 个 HIRC 对象 ID、80 个媒体 ID）的两个内容版本。

右侧“八云日语语音来源”：

- **自动（推荐）**：同时启用语音包和 Playable 时，写入 Playable 内置版本；独立语音包被标记为“同目标语音由 Playable 内置提供”，不会重复写入。
- **优先 Playable 内置**：同上，显式选择。
- **优先独立语音包**：写入独立语音包版本，并跳过 Playable 包内同目标条目。应用时只会重写这一份语音文件（日志里 `apply.file.placed` 应只有一条写文件记录）。

如果只启用其中一个来源，就使用可用的那个。这个“语音来源”只是一个文件目标，不代表两个 MOD 相互排斥。

### 3. Playable Ayane Overhaul：完整载荷，构建号锁定

- 104 个文件、解压约 2.65 GiB；要求 Steam 构建 **22187166**（本机已匹配）和匹配的主程序 SHA-256。
- 独占 `DINPUT8.dll` 与 `Assets\AssetDatabase.dat`；同一时间由本管理器管理的只有 Playable 拥有它们。
- 只把 `DINPUT8.dll` 等原始字节写到游戏目录，管理器进程**从不加载它**，也不运行 `AyaneUpdateCheck.exe` 或包内脚本。游戏启动时当然会加载 `DINPUT8.dll`，这是 MOD 的运行方式。
- 注意：不要在测试过程中点游戏里的 Ayane 更新器或更新 MOD；那会在管理器之外改动被跟踪文件，下一次应用会被“外部改动”预检阻止并记录 drift，之后可用“恢复原始文件”强制还原。

### 4. Seori · 多模式解锁器（v0.1.0 原型，依赖 Playable Ayane 2.3.2）

旧的“黑龙后裔服装”原型没有达到效果，已从目录和状态中撤下。新原型改做**多模式解锁器**：让 Seori 角色槽位在普通/故事、Challenge 与训练场等角色选择界面可选，不再需要处于 Rouge 运行中。第一轮实机已经确认 Challenge 可用，也发现训练场确认被挡住、待机误用 Seori NPC 动作；本轮就是修这两点。

- 源码与模块在 `mods\seori-mode-unlocker\`，可导入包是 `mods\seori-mode-unlocker\dist\Seori Mode Unlocker 0.1.0 proto.zip`（约 2 MB）。
- 依赖：清单 `mod.json` 声明 `playable-ayane` **2.3.2** 与 Steam 构建 `22187166`。未启用 Playable Ayane 2.3.2 时，计划会显示依赖阻塞，不能应用。
- 清单有 2 个模块：`supersede-file` **接管** Playable 的 `DINPUT8.dll`（同 2.3.2 基线 `d502495c…` 上的 6,109,184 字节修补版）；`delta-supersede-file` 接管 `Assets\seori_slot.dat`，ZIP 只带 14 条 16 字节 UID 差分（约 4 KB），管理器在应用暂存时从 Playable 库包读原文件、校验基线并写修补副本（结果 SHA `9cf648ef…`）。Playable 其余 102 个文件保持不变；停用解锁器时这两个文件自动恢复 Playable 原版。
- DINPUT8 现有 **14 项静态字节补丁、137 个不同字节**（A/B/D/E/C 5 组共 11 项选人门槛；F 把普通训练的 `xchg [g58],r12b`→7×NOP，不再清 Seori 可用标志；G 把确认 phase1 回调后的 `je`→6×NOP；**H（本轮关键）把 `0x18037bf10` 的 64 字节 ASCII 白名单哈希从 `e7b16c7f…` 改为 `9cf648ef…`**，与修改后的 `seori_slot.dat` 同步）。若漏掉 H，启动校验 `0x18012dd30` 会把 g58 写 0，游戏记 `Playable Seori unavailable; menu character retained`，Challenge 和训练场都必须退回八云。逐字节清单位于 `mods\seori-mode-unlocker\source\dinput8-unlock-patches.json`；DINPUT8 新输出 SHA 为 `b93c8df3…`。
- 待机修复：Seori 的 MotionList `7099056e…` 本来把 14 个 `wpXX_idle_lp` 键全部指向 `c57c7f4d…`（与 PL2200 `pl2200_idle_lp` 只差 10 字节的 NPC 待机）。现在 14 条都改为 Ayane MotionList `378f91e2…` 的对应逐武器待机（含 wp60/wp61）；不替换模型、其它动作或角色槽。完整映射在 `mods\seori-mode-unlocker\modules\seori-idle-motionmap\payload\seori-idle-motions.patch.json`。
- **不是**作者尚未发布的完整 Seori 剧情适配，不改存档；选中后仍可能在剧情脚本、过场或强制角色段落出错。淘汰旧「黑龙后裔服装」原型的原因见 `经验.md`。
- 本轮修复仍需实机验证：首轮已经验证 Challenge 可用；第二轮看训练场选 Seori 后能否真正进入，以及待机/手部是否用 Ayane 动作。若有异常，取消勾选解锁器并应用，两个文件都会回到 Playable 原版。

  可复现构建：

  ```powershell
  python .\mods\seori-mode-unlocker\tools\build_package.py
  python .\mods\seori-mode-unlocker\tools\verify_payload.py
  ```

  详细测试清单在 `mods\seori-mode-unlocker\README.md`。

## 测试清单（按这个顺序最省事）

1. **首次组合**：保持三个勾选 + 自动语音来源，应用更改；启动游戏。检查：
   - 标题/角色选择界面是否出现 Playable Ayane 的独立槽位；
   - 原来的八云槽位是否变成替换八云的绫音外观；
   - 八云日语语音是否为绫音语音；
   - 故事模式、Rouge Ninja、一场战斗/一次过场是否有崩溃、模型丢失、手/飘带异常；
   - 如果出问题，记下“点了什么、在哪个菜单/章节、是否崩溃”，然后完全退出游戏并恢复原始文件。
2. **语音覆盖来源**：如果第一步可用，回到管理器把语音来源改成 **优先独立语音包**，应用更改（应只重写 1 个文件），再进游戏听同一组日语台词。确认是独立语音包版本还是内置版本更合适。
3. **恢复**：关闭游戏，点击“恢复原始文件”，确认弹窗。管理器应显示恢复/删除数量，并在完成后把三个复选框清掉；再启动一次游戏确认回到原生状态。

如果第一步结果异常，请尽量在恢复前保持游戏和管理器不动，之后我可以直接从日志读出事务、文件哈希和在写入过程中是否有错误。

## 日志：你能提供测试结果，我能完整还原过程

日志在管理器根目录（带 `ng4mm.root` 且与 exe 同级的目录）的 `logs\`；便携版即 `dist\Ng4ModManager-0.2.0\logs\`（界面左下角实时预览，右下角显示会话 ID）。每次启动新建一个会话：

- `logs\session-<会话ID>.jsonl`：**主要排障来源**。一行一个 JSON，包含 `time / tsUtc / seq / level / component / session / event / message / data / exception`。
- `logs\session-<会话ID>.log`：同内容的人类可读文本，带时间与事件名。
- `logs\session-<会话ID>.exit.json`：退出摘要（最后一次计划、应用账本、日志文件路径等）。
- `logs\latest-session.json`：最近一次会话的文件指针。

记录覆盖：

- 应用启动：版本、OS、.NET、进程 ID、是否管理员、命令行、工作目录、日志路径；
- 游戏探测：候选目录、manifest、构建号、EXE 的 SHA-256、最终选择；
- 导入：压缩包 SHA-256、文件数、展开大小、识别配方、库副本复制/复用、不支持/重复项；
- 界面动作：勾选、语音来源切换、刷新、导入、应用、恢复、启动游戏、选择目录；每次动作后都有 `ui.state` 状态快照；
- 计划：生效的 MOD、有效语音来源、规划文件数/字节、补丁槽、阻塞项、警告、待写入/待移除及示例路径；
- 应用预检：游戏是否运行、包完整性、已应用文件逐项 drift 检查、`@image0.csv` 碰撞目标行、磁盘空间、构建限制；
- 事务：`apply.begin` → `apply.file.staged`（逐文件大小/SHA/耗时）→ `apply.journal.prepared` → `apply.file.placed`（逐文件改前/改后哈希）→ `apply.journal.committed` → `apply.commit`；
- 失败/恢复：`apply.rollback.begin`、逐项 `rollback.file`、`apply.rollback.done`；启动时发现未完成事务会记录 `recovery.*`；
- 游戏进程：每 2 秒检查一次，变化时记录 `game.process.transition`；外部修改文件时逐项记录 `drift.file`。

在 PowerShell 里查看某次会话的事件摘要：

```powershell
$log = Get-Content .\logs\latest-session.json -Raw | ConvertFrom-Json
Get-Content (Join-Path .\logs $log.jsonl) | ForEach-Object {
  $e = $_ | ConvertFrom-Json
  '{0}  {1,-8} {2}' -f $e.time, $e.level, $e.event
} | Select-Object -Last 40
```

## 安全边界与尚未解决的事情

- 三个原始包仍按**已核实的 SHA-256 配方**识别（`RecipeCatalog`）。额外支持受控的 `ng4mm-mod/1` 清单包：当前只接受 `kind: seori-mode-unlocker`（`supersede-file` 模块，依赖 Playable Ayane 2.3.2，固定游戏构建），并校验目标/来源路径和文件必须在包内；不符合的清单会被拒绝且不写入。旧 `seori-ddx1-costume` 服装类型已撤下。以后接入更多包时，core 事务层不变、继续扩展 manifest module type 即可。
- 不执行任何 MOD 附带的 `.bat/.cmd/.ps1/.exe`。碰撞覆盖由嵌入的经校验 5,616 字节块生成。
- 不修改游戏存档、Steam 文件或 ReShade 的 `dxgi.dll` / `reshade-shaders`；不触碰 `@image0.dat` 和现有外部补丁 `@patch_image0/1`。`@image0.dat` 在每次成功应用后会记录长度/最后写入时间并写 `apply.image0.verification`。
- 管理器数据在游戏目录的 `.ng4mm\`：`library\packages\`（四包副本）、`snapshots\`（原文件快照，优先同卷硬链接）、`journal\`（未结束事务）、`state.json`。不要手动删除 `.ng4mm` 后再卸载；那样会失去账本和原文件快照。
- 便携管理器根目录（`dist\Ng4ModManager-0.2.0\`）把 `Ng4ModManager.exe`、`mods\`（四个可导入 ZIP）、`ng4mm.root` 放在同一层，`logs\` 与 `manager-data\` 也在这里；可整体复制到另一台机器后选择游戏目录使用。
- 已知未验证项：
  1. **第三轮修复（H 哈希白名单 + 训练场 g58/phase1 + Ayane 待机映射）尚未实机验证**：首轮 Challenge 可用但训练场确认失败；第二轮因漏同步启动校验哈希触发 `Seori unavailable` 并被回退。本轮已补 H；如果仍不可用，先查 `DINPUT8.log` 是否有 `Playable Seori add-on verified`（有才说明校验通过）。
  2. 解锁器不补齐 Seori 的剧情脚本/过场/强制角色段落（作者原话是 Seori 还没做完整流程测试）；
  3. 替换八云 + Playable 的核心组合已由本机实机测试确认，替换八云与其他服装外观不匹配的问题按要求忽略；
  4. 独立语音包覆盖 Playable 内置日语银行后的听感与稳定性仍可选测。
- 首次“应用更改”是测试的重点，不是已经实机认证的稳定版；如果游戏或管理器报错，请保留日志与 `.ng4mm`，先别反复重装。

## 开发与验证

要求：Windows 10/11 x64、.NET SDK 10（本机已有 10.0.301）。WPF 使用系统 .NET 10 Desktop Runtime，不需要联网或管理员权限。

```powershell
# 构建（本机并行 MSBuild 的项目引用求值有静默失败，所以固定 -m:1）
dotnet build .\Ng4ModManager.slnx -c Release -m:1

# 生成可双击的 dist\Ng4ModManager-0.2.0（复制 Release 输出；EXE 与 mods 同层，并放入原始三包+解锁器 ZIP）
powershell -ExecutionPolicy Bypass -File .\scripts\build.ps1

# 自测：只在临时目录创建假游戏，导入真实三个包 + Seori 解锁器 manifest 包，测试依赖阻塞、双模块接管（DINPUT8 + seori_slot 差分）、应用/禁用/回滚/漂移/日志
dotnet .\tests\Ng4ModManager.SelfTest\bin\Release\net10.0-windows\Ng4ModManager.SelfTest.dll

# 查看界面快照（不需要启动真实窗口）：artifacts\ui-main.png
dotnet .\tests\Ng4ModManager.UiSnapshot\bin\Release\net10.0-windows\Ng4ModManager.UiSnapshot.dll .\artifacts\ui-main.png
```

项目结构：

- `src/Ng4ModManager.Core`：状态模型、配方目录、游戏探测、导入/计划、事务/恢复、结构化日志（无 UI 依赖）。
- `src/Ng4ModManager.UI`：WPF 窗口与视图模型（深色主题、右侧语音/计划/实时日志）。
- `src/Ng4ModManager.App`：应用入口、单实例、未处理异常日志、退出摘要。
- `tests/Ng4ModManager.SelfTest`：无副作用的沙盒自测（真实游戏目录只允许 `--real-preflight` 初始化，不安装任何 MOD）。
- `tests/Ng4ModManager.UiSnapshot`：用 WPF 离屏渲染界面快照。
- `mods\seori-mode-unlocker\`：Seori 多模式解锁器的模块化源码（manifest、DINPUT8 补丁清单、构建/校验脚本）；发布 ZIP 在 `mods\...\dist\`，同时被复制到便携管理器根的同级 `mods\`。

参考来源：

- [NG4 Ayane — Nexus mod 123](https://www.nexusmods.com/ninjagaidenfour/mods/123)
- [Playable Ayane — Nexus mod 79](https://www.nexusmods.com/ninjagaidenfour/mods/79)
- [Playable Ayane v2.3.2 发布说明](https://github.com/2023PerfectDark/NG4-Playable-Ayane-Releases/releases/tag/v2.3.2)
- [NG4MOD v2 公开协议（仅供后续适配参考）](https://github.com/yequ172672/RONIN_ng4edit/blob/main/skills/ng4mod-authoring/references/ng4mod-v2/README.md)
