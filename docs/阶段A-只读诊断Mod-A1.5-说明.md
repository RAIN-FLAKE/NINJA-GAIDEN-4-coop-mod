# NG4 阶段 A · 只读诊断 A1.5（Entity 分配历史反查）

## 为什么有这一版

A1.4 实机确认 `0x12da350` 真是 Entity 分配器（7476 次调用，三种 caller：0x12da203 / 0x12d4949 /
0x12da502；返回对象 vtable_rva 0x22e1e40 100% 一致）。但那版的 `alloc_match` 只比较
“最近一次分配”，在状态改变前早已被后续数千次分配覆盖，值恒为 0；抽样日志也没有拍到
PM 实际 entity 的那一条。A1.5 增加分配历史环形缓冲，在 `pm.state changed=1` 时按指针反查。

## 改动

- 静态分配一块 `65536 × 72B ≈ 4.5MB` 的内存（VirtualAlloc，只在本进程；非游戏对象），
  每次 `0x12da350` 返回后写入：`seq, entity, rcx, rdx, r8, r9, vtable, caller_rva, tid, vtable_ok`。
- `pm.state changed=1` 且 entity 非空时，全量扫描此历史寻找 `entity == state_entity`，
  新写一行：

```text
pm.alloc_match call=... state_entity=0x... found=1 alloc_seq=...
  alloc_caller_rva=0x... alloc_tid=... alloc_rcx=... alloc_rdx=...
  alloc_r8=... alloc_r9=... alloc_vtable_ok=1
```

- `pm.state` 去掉了旧的误导字段 `alloc_match`；改为独立 `pm.alloc_match` 行（found=0/1）。
- 其它四个只读 Hook、14+3 AOB（required 6）、日志限流逻辑与 A1.4 相同。
- 版本：`build=A1.5 diagnostic_version=1.0.5`，WINMM `1.0.5-a15`。

仍是纯只读诊断：**不生成 NPC、不写游戏对象、不联网**。

## 制品

- `dist/Ng4ReadonlyDiag-A1.5-1.0.5.zip`：334,995 字节
  - SHA-256 `0AAA88F139497AD7717F16886D33AC730314AA0F207347D8A98CA7385C336675`
- `build/readonly-diag-a15/WINMM.dll`：899,584 字节
  - SHA-256 `CB569759EF8BD7A204A12C028210B558D64991DE5F10D13E43EF13D088EF001A`
- 清单 id `ng4-readonly-diag-a15`，version 1.0.5，kind `ng4-steam-coop`。
- `scripts/build-readonly-diag-a15.ps1`、`packaging/ng4diag-readonly-a15/mod.json`。

验证：`RESULT PASS main=14 aux=3`；`-Wall -Wextra` 无告警；宿主机 LoadProbe exit 0；
宿主机加载日志有 `alloc.history enabled=1 capacity=65536 record_bytes=72`。尚未实机。

## 操作

1. 关游戏；管理器关闭 **A1.4**。
2. 其它模组设定保持原样（Playable Ayane、Seori mode 等）。
3. 导入 `Ng4ReadonlyDiag-A1.5-1.0.5.zip`，启用 **“NG4 阶段A · 只读诊断 A1.5（Entity 分配反查）”**，应用。
4. 正常启动、读普通存档，走几步停 5–10 秒，正常退出。
5. 发回同一个 `Ng4Coop\ng4-diag-a1.log`。

## 通过标准

- 先确认 `aob.summary ... required_unique=6/6 all_unique=1 gate=PASS`、`hook.ready count=4`。
- 找 `pm.alloc_match ... found=1`：`alloc_caller_rva` 预期为 `0x12da502`（0x12da490）或
  `0x12d4949`/`0x12da203` 之一；`alloc_seq` 即对应分配调用号。
- 若两次 changed=1 都 `found=1`，则**实机同一指针证明**：PM 当前受控 Entity 就是
  `0x12da350` 返回的对象；普通角色 Entity 的创建链闭合。
- 若 found=0，核对 A1.4 已知的 `entity_vtable_rva=0x22e1e40` 与 pm.state entity 是否仍是同一对象；
  可能是 ring 覆盖（不太可能 65536）或 entity 非经 `0x12da350`（再调整）。
