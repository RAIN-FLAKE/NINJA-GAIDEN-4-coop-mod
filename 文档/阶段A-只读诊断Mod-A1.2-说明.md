# NG4 阶段 A · 只读诊断 A1.2（深栈版）

## 1. 为什么还要跑一版

A1.1 已实机成功并证明三个观察 Hook、Pl0000 解析链（`vtable_ok=1`）和两次 `Pl0000` 创建链；
但当时 `backtrace` 只取 12 帧，停在 `0x1bd8fb1`（函数 `0x1bd8f90`）。A1.2 只做三件小改动：

1. 用实机 `aob.probe` 修正过的 14 条主 AOB（不再依赖运行时 `CC` padding）。
   - `follow_npc_impl_update`：5 个 padding 字节改 `??`，其余 36 字节保留；
   - `entity_slot_register_thunk`：取 19 字节前缀；
   - 在 `.org` 上 14 主 + 2 辅助仍全部唯一（C++ 自测相同 PASS）。
2. 三个观察 Hook 的 backtrace 从 12 帧扩到最多 24 帧，看 `0x62b9f0` / `0x1b7f790` /
   `0x1bd8f90` 以上是谁触发；这是下一步找真正 spawn/owner 入口的线索。
3. `pm.state` / `entity.register` / `pl0000.factory` 日志增加 `tid=<线程号>`；
   `entity.register` 增加 `entity_vtable` / `entity_vtable_rva`（确认它是不是 MainGameInstance 类对象）。

仍然是**只读观察**：不生成 NPC、不写游戏对象、不联网、不建 UI。仍只在 required 5 条通过后
安装原来的三个 15/16/18 字节可恢复 trampoline；required 不唯一仍 abort。
A1.2 的 gate 仍是 required=5/5 的宽松门：**预计** `main_unique=14/14 ... all_unique=1 gate=PASS`。
如果仍有 advisory 缺失，会继续 PASS_WITH_ADVISORY 并写 `aob.probe`；不会盲装缺失条目的 Hook。

## 2. 制品与哈希

- `dist/Ng4ReadonlyDiag-A1.2-1.0.2.zip`：332,712 字节
  - SHA-256 `72A0849CCF0738C2594D2B99368A5F62F68FE40C6AC4AE314F034CADA0DAE1AF`
- `build/readonly-diag-a12/WINMM.dll`：894,464 字节
  - SHA-256 `239CC030C1275387A2EA19A115731281C3D4A0FF3DD23CAC5DB936B08EEE9BFA`
- 清单 `ng4-readonly-diag-a12`，version 1.0.2，kind `ng4-steam-coop`，目标 `WINMM.dll`。
- 新构建脚本 `scripts/build-readonly-diag-a12.ps1`；新清单 `packaging/ng4diag-readonly-a12/mod.json`。
- 源码仍是 `src/Ng4DiagA/`（当前版本串 `1.0.2-a12`）。
- 本次源码变更：`diag_core.cpp` backtrace 数组 12→24、日志文本 512→1024、新增 tid 与 entity_vtable；
  `winmm_diag.cpp` 版本串；`aob_verify.py` 的两条修正 pattern；`aob_table.inc` 自动再生。

已做本地验证：

- `diag_a1_selftest.exe`：`RESULT PASS main=14 aux=2`；
- `LoadProbe.exe`：导出转发正常、exit 0；
- `diag_a1_failprobe.exe`（非游戏进程）：`aob.summary ... required_unique=0/5 ... gate=FAIL`
  →`hook.abort reason=required_aob_not_unique hooks_installed=0 ready=0`，未安装 Hook。
- 尚未实机运行 A1.2。

## 3. 这次怎么操作

1. 关游戏；管理器里**关闭旧 A1.1**（`NG4 阶段A · 只读诊断 A1.1`），不要启用旧 A1.1。
2. 保持 `playable-ayane`、`seori-mode-unlocker` 和其它设置与上次完全一致（不要关它们）。
3. 导入 `dist/Ng4ReadonlyDiag-A1.2-1.0.2.zip`，启用
   **“NG4 阶段A · 只读诊断 A1.2（深栈/全 AOB）”**，应用。
4. 正常启动，读同一类普通存档，走几步停 5–10 秒，正常退出。
5. 发回新增的 `Ng4Coop\ng4-diag-a1.log`（仍然追加在同一文件，无需删除旧日志）。

## 4. 新增日志看点

- `aob.summary main_unique=14/14 aux_unique=2/2 required_unique=5/5 all_unique=1 gate=PASS`
  （预期，实机再确认）。
- 两条 `pl0000.factory` 的 `backtrace=` 现在应有超过 12 个 `>`；重点看 `0x1bd8fb1` 之后的新帧。
- `pm.state` 的 `backtrace` 也会变长（固定 scheduler 链）；每个细节带 `tid=`。
- `entity.register ... entity_vtable=... entity_vtable_rva=...`：若 vtable_rva 命中 MainGameInstance 类表
  （静态已知 0x2326128 附近，实际以下次日志为准），则进一步证明只命中的是这个基础对象；
  若还有新的 `entity.register` 出现，说明该阶段有更多实体通过 `0x1B54BF0`，立即查看其 caller/backtrace。
- 仍关注 `pm.state vtable_ok=1`、`entity.register slot_entity_ok=1`；若出现 `gate=FAIL`/`hook.abort`/
  `exception.unhandled` 则把日志发回，不进入生成测试。

**目的**：用 A1.2 的更深 backtrace 找 `0x62b9f0` 以上触发链及普通场景 Entity 建表入口；
确认之前再决定下一支是否做真正的 spawn 测试。A1.2 仍然不是生成测试。
