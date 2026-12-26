# NG4 阶段 A：只读诊断测试 Mod A1 说明

> 这是最初的 A1.0 全门版本说明（实测 12/14，未安装 Hook）。实际结果与修正版 A1.1 见
> `阶段A-只读诊断Mod-A1.1-说明.md`。

## 1. 这版是什么

产物：`dist/Ng4ReadonlyDiag-A1-1.0.0.zip`

这是一个**独立诊断 Mod**，不是联机版，也不是生成版：

- 启动时在当前主模块里扫描 14 条主 AOB，并扫描 2 条只用于解析 `Pl0000` 的辅助 AOB。
- 只有全部 16 条都恰好唯一命中，才安装 3 个可恢复 trampoline。
- 观察 `PlayerManager::update`、实体槽登记核心 `0x1B54BF0`、可选 `Pl0000` 工厂 `0x6151B0`。
- **不生成任何对象，不写任何游戏对象字段，不联网、不建 UI、不改任务/镜头/输入/存档。**

必须说明的技术点：要拦截函数入口，必须通过 `VirtualProtect` 临时改代码页，把目标函数前
15/16/18 字节改成跳转；原字节保存并复制进 trampoline，安装失败/正常卸载会恢复。
除此之外没有数据内存写入。“只读”指不写游戏对象/状态。

当前状态：**已构建、离线自测通过、宿主机加载与 AOB 失配退避路径已验证；尚未在真实游戏运行。**

## 2. 制品与源码改动

### 主要产物

| 路径 | 说明 |
|---|---|
| `dist/Ng4ReadonlyDiag-A1-1.0.0.zip` | 管理器可导入的 ng4mm-mod/1 测试包 |
| `build/readonly-diag-a1/WINMM.dll` | 同一 payload 的独立副本 |
| `build/readonly-diag-a1/build-info.json` | 本次 DLL/ZIP 大小与 SHA-256 |

本次最终构建：

- `WINMM.dll`：891,392 字节，SHA-256 `A0E681988DA1909B6517B652D6B9130A4E1039F0504555BFA38747ED745114BB`
- `Ng4ReadonlyDiag-A1-1.0.0.zip`：331,152 字节，SHA-256 `06E5BAAC29AF53D767532738C2C495BF8DB03A9A68D477A055A3BB4083E6F04F`

### 工程新增/修改清单

新增：

- `src/Ng4DiagA/winmm_diag.cpp`：独立 WINMM 转发壳，只创建诊断 worker，不导入联机/overlay/Steam 代码。
- `src/Ng4DiagA/diag_core.hpp`、`src/Ng4DiagA/diag_core.cpp`：AOB 门控、trampoline、三个只读观察器、日志限流、末阶段异常日志。
- `src/Ng4DiagA/aob_scan.hpp/.cpp`：宿主自测和运行时共用的通配符 AOB 扫描器。
- `src/Ng4DiagA/aob_table.inc`：由已验证 JSON 自动生成的 14 主 + 2 辅助规则。
- `src/Ng4DiagA/README.md`：源码简表。
- `tests/native/diag_a1_selftest.cpp`：直接用 C++ 扫描 `.org` 的 AOB 自测。
- `tests/native/diag_a1_failprobe.cpp`：宿主加载并等待 AOB 超时的退避路径探针（只在本次工作区验证，不交付给游戏）。
- `scripts/build-readonly-diag-a1.ps1`：独立构建、自测、打包。
- `packaging/ng4diag-readonly-a1/mod.json`：ng4mm-mod/1 清单。
- `研究/静态逆向/tools/generate_diag_a1_aob_header.py`：从 JSON 生成 C++ AOB 表。
- `研究/静态逆向/output/aob_aux_candidates.json`：2 条解析辅助 AOB 的校验记录。

对既有文件只做了：

- `研究/静态逆向/tools/aob_verify.py` 增加 `AUX_CANDIDATES`/`aob_aux_candidates.json`；
- 其余既有 Mod、管理器、游戏目录、状态账本均未改。

## 3. Hook 行为

### 3.1 AOB 启动门

当前主模块 `GetModuleHandleW(nullptr)` → 解析 PE `.text` → 对 14+2 条逐条扫描。
如果首轮未全中，每 250 ms 重试，最多 25 秒。

通过时日志 16 条 `aob.rule ... status=OK` 和 `aob.summary ... all_unique=1`。
未通过时写 16 条 `status=MISS/MULTI_OR_SHIFTED`、`aob.summary ... all_unique=0`、
`hook.abort reason=aob_not_unique hooks_installed=0 ready=0`，然后 worker 退出；**一个 Hook 都不装**。

### 3.2 三个观察 Hook

| 名称 | RVA | 覆盖字节 | 行为 |
|---|---:|---:|---|
| `player_manager_update` | `0x62D460` | 18 | 调原函数；之后如果 `[self+0x2238]` 有 EntityId，则经 `0x84840→0x84BB0` 得到 `Pl0000*` 并读 vtable。只读 `+0x20/+0x14BC` 附在日志中。 |
| `entity_slot_register` | `0x1B54BF0` | 16 | 调原函数；记录返回地址（`caller_rva`）与短 backtrace、新 Entity 指针、store、成功时的 slot/token/index/generation/active。 |
| `pl0000_factory`（可选，已实现） | `0x6151B0` | 15 | 调原函数；读 `out+0x30` 的 holder，再读 `holder+8` 的 `Pl0000*`、vtable，并记录返回地址/backtrace。 |

辅助函数 `0x84840`（EntityId→BehaviorComponent）与 `0x84BB0`（运行时确认 `app::Pl0000`）
只被调用/读取，不改写。两条辅助 AOB 的字面 RIP 位移也纳入唯一命中要求。

`caller_rva` 是返回地址减主模块基址；`backtrace` 是从该 Hook 的调用者开始的若干返回地址 RVA。
它们用于找“正常场景实体的创建调用者”。

### 3.3 日志限流

- `PlayerManager::update`：所有调用计数；`pm.enter`/`pm.state` 仅在首次 3 次、EntityId 改变、
  或每第 120 次（约 2 秒，60 fps 下）打印一次详情；`diag.summary` 每 10 秒一次。
- `entity_slot_register`：所有调用计数；首次 64 次全记，之后每个**新 caller RVA**首见必记
  （最多 48 个 caller），其余每第 256 次抽 1 条。每 10 秒输出 `entity.callers distinct=...
  list=0xRVA:count,...`，所以即使明细被限流，所有 caller RVA 和次数仍会汇总。
- `pl0000_factory`：首次 16 次、新 caller 首见、其后每第 64 次记一条。

所有日志行写入 `<游戏目录>\Ng4Coop\ng4-diag-a1.log`，每行 `FlushFileBuffers`。
不写其它文件。

### 3.4 异常与安全

- 写入前用 `VirtualQuery` 检查整段地址处于 `MEM_COMMIT` 且是可读页；读不合法就不读，`pm.state` 带状态。
- trampoline 指针在写入 Hook 跳转前发布，避免另一游戏线程刚进 detour 时读到空指针；
  恢复时只恢复原代码，不释放 trampoline（避免并发线程仍在 trampoline 内时 use-after-free）。
- 任何 Hook 安装/回滚失败都写 `hook.*` ERROR 并恢复已装 Hook，`ready=0`。
- 设置未处理异常过滤器：若进程最终异常退出，写 `exception.unhandled code=... rip_rva=...
  last_stage=<n>(<阶段名>) hooks_disabled=1`；随后把观察逻辑切为禁用（Hook 的 stdcall
  trampoline 仍可原样透传）并继续交给原异常链。
- 每行同步 flush，所以即使崩溃，最后一条 `*.enter`/`*.after_original` 就是已完成的阶段。

## 4. 构建与验证

工作区已实际运行：

```powershell
& .\scripts\build-readonly-diag-a1.ps1
```

脚本从 `研究/静态逆向/output/aob_candidates.json` 与 `aob_aux_candidates.json`
重新生成 `aob_table.inc`，编译并运行 `diag_a1_selftest.exe`，然后编 DLL、复制 payload、
打包。

环境：Windows PowerShell 5.1 可直接运行（脚本特意保持 ASCII-only），
`clang++`（x86_64-w64-windows-gnu，本次 22.1.8）在 PATH，Python 3.13。
独立工具链路径与既有 `build-probe.ps1` 相同。

已验证：

1. `aob_verify.py`：14 条主 AOB 在 `.org .text` 唯一命中；2 条辅助 AOB 也唯一命中。
2. `diag_a1_selftest.exe`：C++ 扫描器结果 `RESULT PASS main=14 aux=2`。
3. `llvm-readobj --coff-exports`：39 个 WINMM 导出；与既有可工作的 Ng4Coop WINMM 相同。
4. `llvm-readobj --coff-imports`：只依赖 KERNEL32 + UCRT（与既有 WINMM 一样），
   不含 Steam/User32/GDI/WS2_32。
5. 宿主机 `LoadProbe.exe` 加载本 DLL：`timeGetDevCaps=0 begin=0 end=0 sound=1`、exit 0。
6. 宿主 `diag_a1_failprobe.exe` 等待 28 秒：日志出现 16 条 `aob.rule ... status=MISS`、
   `aob.summary ... all_unique=0`、`hook.abort ... hooks_installed=0`、`worker.exit`，未崩溃。

**没有验证的**：在真实游戏进程里 AOB 命中、三个 Hook 的运行时行为和日志样本；
必须由用户按下面步骤运行 A1。

## 5. 安装与操作

1. 关闭游戏。
2. 在 Ng4ModManager 中先**禁用**现有的 `ng4-steam-coop`（NG4 Co-op 基础验证 0.1）；
   两者同为 `ng4-steam-coop`/WINMM 入口，不能同时启用。不要卸载它。其余角色 MOD 可保持原样。
3. 导入 `dist/Ng4ReadonlyDiag-A1-1.0.0.zip`。
4. 启用 `NG4 阶段A · 只读诊断 A1`，应用；确认管理器无 blocker。
5. 正常启动游戏，读取一个普通存档并进入可操作地图：
   - 正常走到可动状态，停 5–10 秒；
   - 如方便，进出一次门/小切换一次场景，触发新实体加载；
   - 不需要做特定连招或去特定地图，千万不要进入照片模式即可（它只影响可选方法观察价值）。
6. 正常退出游戏。
7. 把 `<游戏目录>\Ng4Coop\ng4-diag-a1.log` 整个发给我。若进不去/崩溃，也发这个日志并说明崩溃时间。
8. 在管理器关闭 A1，重新启用原 `ng4-steam-coop` 即恢复原状态。

## 6. 收到日志后看什么

- `aob.summary main_unique=14/14 aux_unique=2/2 all_unique=1`：静态地址在当前游戏版本匹配。
- 三条 `hook.install ... status=OK` 和 `hook.ready count=3`：三个观察入口已装上。
- 第一条 `pm.state`：若 `vtable_ok=1`，说明 `[PM+0x2238] → BehaviorComponent → Pl0000` 在实机成立，
  同时得到当前受控角色指针/vtable；`call` 数值应持续增长，`diag.summary pm_calls=...` 也在涨。
- `entity.register ... new_caller=1 slot_entity_ok=1`：实体登记成功，`slot/token` 与静态推导一致。
  这条记录的 `caller_rva` 与 `backtrace` 就是下一步要看的“正常场景实体创建调用者”。
- 末尾 `entity.callers distinct=... list=0x...:N,...`：即使明细被限流，也能看到全部不同 caller 及次数。
- 若 `pl0000.factory` 出现：记录生成对象的 holder/Pl0000/vtable；若未出现不算失败，正常场景可能
  在 Hook 装上之前就已创建完原玩家。
- 若出现 `hook.abort` 或 `hook.install_failed`：没有装 Hook，把日志发回，按 `aob.rule` 中
  `status=MISS/MULTI_OR_SHIFTED` 的 `id/rva/hits/first_rva` 调整静态表。
- 若出现 `exception.unhandled`：记录 `last_stage` 与 `rip_rva`，先禁用 A1 回滚，再把日志发回。

判定 A1 成功的条件：`all_unique=1` + `hook.ready count=3` + 持续 `pm.state vtable_ok=1` +
至少一条 `entity.register slot_entity_ok=1/new_caller=1`（或至少 `entity.callers` 非空）。
若通过，下一步只根据 `entity.register` 的 caller/backtrace 回溯正常实体创建函数；
暂不开始生成 NPC。
