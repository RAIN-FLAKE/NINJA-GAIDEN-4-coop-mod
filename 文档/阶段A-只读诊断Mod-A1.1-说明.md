# NG4 阶段 A：只读诊断 A1.1（A1 实机日志之后的修正版）

## 1. A1.0 实机日志结论

用户已运行 A1.0。实际日志：
`J:\SteamLibrary\steamapps\common\NINJAGAIDEN4\Ng4Coop\ng4-diag-a1.log`
中的首个主模块 `NINJAGAIDEN4-Steam.exe`（pid 17460）：

- `aob.scan_wait main_unique=12/14 aux_unique=2/2 status=WAIT`
- `aob.summary main_unique=12/14 aux_unique=2/2 all_unique=0`
- `hook.abort reason=aob_not_unique hooks_installed=0 ready=0`

缺失的两条：

| id | 预期 RVA | 日志 |
|---|---:|---|
| `follow_npc_impl_update` | `0x4EA830` | `hits=0 first_rva=none status=MISS` |
| `entity_slot_register_thunk` | `0x1CF49F0` | `hits=0 first_rva=none status=MISS` |

结论：A1.0 的门控按设计工作，**未安装任何 Hook**。这不是 Hook 崩溃：
`hook.ready` 没有出现。其余 12 条主 AOB 与 2 条解析辅助 AOB 均命中预期 RVA。
日志末尾混入的 pid 25108 `AyaneUpdateCheck.exe` 是另一个进程自己的加载，不是主模块结果。

**A1.1 实机结果更正（2026-12-25 后续）**：`aob.probe` 显示两处入口字节本身完全正常，
无 E9/FF25 改写；MISS 只因原 AOB 末尾带有 `.org` 的 `CC` padding，而运行时那块填充不同。
因此 A1 当时“旧 Mod 改入口”的怀疑已被证伪。实测与修正后 AOB 见
`研究/证据/NG4-阶段A-A1.1-实机日志-2026-12-25.md`；本节以下保留 A1.1 的原始设计说明。

## 2. A1.1 改了什么

核心观察仍然只需要并实际安装这三个入口：

- `player_manager_update` — `0x62D460`
- `entity_slot_register` — `0x1B54BF0`
- `pl0000_factory` — `0x6151B0`

以及解析辅助：`resolve_get_behavior` `0x84840`、`resolve_cast_pl0000` `0x84BB0`。

A1.1 将 AOB 门分成两层（`IsRequiredMainRule`）：

- **required**：上面 3 条主 AOB + 2 条辅助 AOB（共 5）。任一不唯一仍立即写
  `hook.abort reason=required_aob_not_unique hooks_installed=0 ready=0` 并退出，不装 Hook。
- **advisory**：其余 11 条主 AOB 仍逐条扫描并写 `aob.rule ... required=0 status=...`。
  缺失不再阻止核心观察，且对每条缺失会在预期 RVA 处 dump 64 字节：

```text
aob.probe idx=00 id=follow_npc_impl_update expected_rva=0x4ea830 addr=0x... first_bytes=...
aob.probe idx=00 patched=1 opcode=E9 rel32=0x... target=0x... target_rva=0x... 
aob.probe idx=00 target_module_base=0x... target_module_rva=... target_module=...\DINPUT8.dll
```

`opcode=E9/FF25` 会解出跳转目标属于哪个已加载模块；若只是签名尾部变化，则保留原始字节供续查。
实测两条 MISS 均不是跳转，而是模式末端 padding 不一致；修正版 pattern 已写回
`aob_candidates.json`（`0x4EA830` 把 5 个 padding 改 `??`；`0x1CF49F0` 取 19B 前缀）。

通过 required 后会输出：

```text
aob.summary main_unique=12/14 aux_unique=2/2 required_unique=5/5 all_unique=0 gate=PASS_WITH_ADVISORY
hook.install ... status=OK
hook.ready count=3 observe_only=1 object_writes=0
```

实机已经得到 `gate=PASS_WITH_ADVISORY` 并安装全部 3 个 Hook，`hook.ready count=3`。
`gate=PASS_WITH_ADVISORY` 是 A1.1 允许继续的正常门；`gate=FAIL` 才会 abort。
其余日志（pm.state、entity.register、entity.callers、pl0000.factory、diag.summary）格式与 A1.0 相同。
A1.1 还增加 `modules.info main=... dinput8=... winmm_self=...`，用于把 `aob.probe` 的跳转目标对到 DINPUT8。

**仍然不生成 NPC、不写游戏对象、不联网、不建 UI、不改任务/镜头/输入。** 仍只安装 3 个可恢复的只读 trampoline。

## 3. 制品

- `dist/Ng4ReadonlyDiag-A1.1-1.0.1.zip`
  - 332,619 字节
  - SHA-256 `9D031DAA7E10E1873148CCF4FF649A96B7D829989016C2CE1FB9169F62F99D67`
- `build/readonly-diag-a11/WINMM.dll`
  - 893,440 字节
  - SHA-256 `46D8EB895D504D13EB2C490567841108B1951DC436EA0566B05FEF73B7ACF613`
- 清单 id：`ng4-readonly-diag-a11`，version `1.0.1`，kind `ng4-steam-coop`，目标仍是 `WINMM.dll`。
- 构建脚本：`scripts/build-readonly-diag-a11.ps1`（复制 A1.0 流程，改 build/payload/zip 路径）。
- 清单：`packaging/ng4diag-readonly-a11/mod.json`。
- 源码仍是 `src/Ng4DiagA/`（A1.1 修改了 `diag_core.cpp` 的门控、补探针、版本串，`winmm_diag.cpp` 的版本为 `1.0.1-a11`）。

## 4. 本次构建已验证

- `diag_a1_selftest.exe`（共享 C++ 扫描器）仍：`RESULT PASS main=14 aux=2`（在 `.org` 上所有 16 条唯一）。
- 宿主机 `LoadProbe.exe`：导出转发正常，exit 0。
- 宿主机 `diag_a1_failprobe.exe`（A1.1 DLL，非游戏进程，等待 25 s）：
  出现 `aob.summary ... required_unique=0/5 ... gate=FAIL`，
  接着 `hook.abort reason=required_aob_not_unique hooks_installed=0 ready=0`，
  `worker.exit`；无 Hook 安装、无崩溃。
- A1.1 实机已跑：pid 31892，15360 次 PM 回调、2 次 factory；详见 A1.1 实机日志证据。

## 5. 用户这次怎么做（A1.1 已执行完；留作复现）

1. 关游戏。
2. 在管理器里只关闭旧的 **A1.0**（`NG4 阶段A · 只读诊断 A1`）并应用；**A1.1 导入前不要启用它**。
3. **保持上次的 Playable Ayane / Seori 模式解锁等设置原样**，不用切换存档环境。
4. 导入 `dist/Ng4ReadonlyDiag-A1.1-1.0.1.zip`，启用 **“NG4 阶段A · 只读诊断 A1.1（核心 AOB 门）”**，应用。
5. 正常启动、读同一类普通存档、进入可操作地图，走几步站 5–10 秒，正常退出。
6. 发我整个 `J:\SteamLibrary\steamapps\common\NINJAGAIDEN4\Ng4Coop\ng4-diag-a1.log`（会追加在 A1.0 日志后）。

## 6. 日志重点

- 先看 `aob.summary ... required_unique=5/5 gate=PASS_WITH_ADVISORY`（如果仍 FAIL 就把日志发回）。
- 看两个 `aob.probe` 的 `first_bytes` / `opcode` / `target_module`：判断 0x4EA830 与 0x1CF49F0 是否被旧 Mod 改成跳转，以及跳到哪个模块（可能是 `DINPUT8.dll`）。
- 通过门后找 `hook.ready count=3`。
- 找 `pm.state ... vtable_ok=1` 与 `entity.register ... caller_rva=... backtrace=... slot_entity_ok=1`。
- `entity.callers ... list=0x...:N` 是正常场景实体的登记调用者分布，也是本轮真正的目标。
- 若没有 `hook.ready`，找紧邻的 `hook.abort` / `hook.install_failed`；不要继续生成测试。
