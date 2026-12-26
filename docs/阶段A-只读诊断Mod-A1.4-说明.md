# NG4 阶段 A · 只读诊断 A1.4（Entity 分配观察）

## 目的

A1.3 实机得到普通 Entity 的 `entity_vtable_rva=0x22e1e40`。静态追到构造器 `0x12839d0`
唯一 caller `0x12da394`，位于分配函数 **`0x12da350`**；该函数 caller 之一 `0x12da490`
正好在实机 `Pl0000` 创建栈上。A1.4 增加第四个只读 Hook，直接验证这条 `0x12da350`
分配链。

## 改动

- `aob_verify.py` 的 `AUX_CANDIDATES` 新增 `entity_allocator`（27B、`0x12DA350`、`.org` 唯一）。
  现在主表 14 + 辅助 3 = 17 条；required = 主 3 + 辅助 3 = 6。
  全唯一时仍是 `main_unique=14/14 aux_unique=3/3 all_unique=1 gate=PASS`。
- `diag_core.cpp` 新 hook `entity_allocator`（`kStealAlloc=16`，远跳 trampoline），
  返回原函数返回值，不动对象。
- Hook 日志：

```text
alloc.enter tid=... call=... caller_rva=0x... rcx=0x... rdx=0x... r8=0x... r9=0x...
entity.alloc tid=... call=... caller_rva=0x... backtrace=... rcx=... rdx=... r8=... r9=...
             entity=0x... vtable=0x... vtable_rva=0x... vtable_ok=1 new_caller=... caller_count=...
```

  首次 32 次每次记录；之后每个新 caller 首见必记（最多 16 个）；再后每第 64 次抽样。
  每 10 秒 `diag.summary` 追加 `alloc_calls=... alloc_logged=... alloc_last=0x... alloc_vtable_ok=...`，
  并输出 `alloc.callers distinct=... overflow=... list=0x...:N,...`。
- `pm.state` 追加 `alloc_match=0/1`：当前 Entity 是否等于最近一次 `0x12da350` 返回对象。
- `hook.ready count=4 observe_only=1 object_writes=0`。
- 版本：build=A1.4 diagnostic_version=1.0.4，WINMM 1.0.4-a14。

**仍不生成 NPC、不写对象、不联网。**

## 制品

- `dist/Ng4ReadonlyDiag-A1.4-1.0.4.zip`：334,422 字节
  - SHA-256 `7A070C5276D507B2014A52C515A2E82C7B517DAB9B5DD33707F4F9E80407D1EE`
- `build/readonly-diag-a14/WINMM.dll`：899,072 字节
  - SHA-256 `104516B38E8891A15C5B86B187BA8AF843BC7474ECD6563CFC68B677BD125338`
- 清单 id `ng4-readonly-diag-a14`，version 1.0.4，kind `ng4-steam-coop`。
- `scripts/build-readonly-diag-a14.ps1`、`packaging/ng4diag-readonly-a14/mod.json`。

构建自测：`RESULT PASS main=14 aux=3`；`LoadProbe.exe` 转发正常；未安装 Hook 的
宿主机 failprobe 输出 `required_unique=0/6 gate=FAIL → hook.abort hooks_installed=0`，无崩溃。
尚未实机运行。

## 用户操作

1. 关游戏；管理器里关闭 **A1.3**。
2. Playable Ayane、Seori 模式解锁等保持原样。
3. 导入 `Ng4ReadonlyDiag-A1.4-1.0.4.zip`，启用
   **“NG4 阶段A · 只读诊断 A1.4（Entity 分配观察）”**，应用。
4. 正常启动、读普通存档，走几步停 5–10 秒，正常退出。
5. 发回同一 `Ng4Coop\ng4-diag-a1.log`。

## 日志重点

- `aob.summary main_unique=14/14 aux_unique=3/3 required_unique=6/6 all_unique=1 gate=PASS`
  及 `hook.install name=entity_allocator rva=0x12da350 ... status=OK`、`hook.ready count=4`。
- `entity.alloc`：重点看 `caller_rva`：预期出现 `0x12da4fd`（0x12da490）、`0x12da1fe`
  （0x12da1c0）、`0x12d4944`（0x12d4920）中的哪些；参数 `rcx/rdx/r8/r9`；
  返回 `entity` 的 `vtable_rva=0x22e1e40`。
- 随后的 `pm.state ... entity=0x... alloc_match=1` 若成立，就直接证明这个 Entity 就是
  PlayerManager 的受控对象；若 `alloc_match=0`，比较两侧指针和先后时间再判断。
- `alloc.callers` 汇总每种 caller 的调用次数。

目的：确认 A1.4 所捉的正常场景 Entity 分配链是否完整成立；确认后才设计最小生成实验。
