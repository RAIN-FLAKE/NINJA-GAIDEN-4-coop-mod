# NG4 阶段 A · 只读诊断 A1.3（48 帧深栈）

## 为什么有这一版

A1.2 已实机结果：`14/14 AOB PASS`，三个 Hook 正常；第二次 `Pl0000` 创建暴露了一条新的
`SceneObjectState=5` 相关调用链。但 24 帧在 `0x1296c03`（函数 `0x1296ba0`）截断，还看不到
是谁在更外层调用它。A1.3 只把 backtrace 上限从 24 扩到 48 帧，并在 `pm.state` 增加
`entity_vtable_rva` / `behavior_vtable_rva`，仍为纯只读观察。

## 改动

- `CaptureBacktraceRvas` 的帧缓冲和上限：24 → 48；三个 Hook 的 backtrace 数组 24 → 48；
  文本缓冲 1024 → 2048。
- `pm.state` 增加 `entity_vtable_rva=... behavior_vtable_rva=...`
  （从当前解析到的 entity/behavior 读首 qword，减主模块 base 得 RVA）。
- 版本：`build=A1.3 diagnostic_version=1.0.3`，WINMM 版本 `1.0.3-a13`。
- AOB 表与 A1.2 相同（14 条已按真实 padding 修正、14+2 唯一）。
- 仍未改变 hook 安装逻辑：required 规则不唯一则 abort；required 5 条通过才安装。

## 制品

- `dist/Ng4ReadonlyDiag-A1.3-1.0.3.zip`：333,012 字节
  - SHA-256 `CD62441D0E8605BC8C7F7659E70295CBF9A4DAE63F2964A4038EA6D9CC475531`
- `build/readonly-diag-a13/WINMM.dll`：895,488 字节
  - SHA-256 `3CCA79F4A888FE84A6A625FB1185F3996DEC9CE0E3CE659AC5093BD31B7DA3DF`
- 清单 id `ng4-readonly-diag-a13`，version 1.0.3，kind `ng4-steam-coop`。
- 新构建脚本 `scripts/build-readonly-diag-a13.ps1`、新清单 `packaging/ng4diag-readonly-a13/mod.json`。

已做：

- 共享 C++ 自测 `RESULT PASS main=14 aux=2`；
- `-Wall -Wextra` 语法检查无输出；
- 宿主机 `LoadProbe.exe` 转发正常、exit 0。

## 用户操作

1. 关游戏。管理器里关闭 **A1.2**（“NG4 阶段A · 只读诊断 A1.2（深栈/全 AOB）”）。
2. 保持 Playable Ayane、Seori 模式解锁等设置原样。
3. 导入 `Ng4ReadonlyDiag-A1.3-1.0.3.zip`，启用
   **“NG4 阶段A · 只读诊断 A1.3（48 帧深栈）”**，应用。
4. 正常启动、读普通存档，走几步站 5–10 秒，退出，把同一 `Ng4Coop\ng4-diag-a1.log` 发我。

## 日志重点

- `aob.summary ... main_unique=14/14 ... all_unique=1 gate=PASS`（应与 A1.2 相同）。
- `pl0000.factory` 的 `backtrace=` 在 `0x1296c03` 后是否还有更多帧；重点找是谁调用
  `0x1296ba0`（静态候选 caller 0x14d4496/0x1b8d0e2/0x1b909d8）。
- `pm.state` 新字段：`entity_vtable_rva`、`behavior_vtable_rva` 是否在两次状态都一致，
  以及它们是否命中已知类型（Entity/Behavior 类表）。
- 仍看 `vtable_ok=1`、`entity.register ... entity_vtable_rva=0x2326128`（MainGameInstance）。
- 若 `hook.abort` 或 `exception.unhandled` 出现，停手把日志发回。

本版仍**不生成 NPC、不写游戏对象、不联网**。在拿到更外层 caller 前不进入生成测试。
