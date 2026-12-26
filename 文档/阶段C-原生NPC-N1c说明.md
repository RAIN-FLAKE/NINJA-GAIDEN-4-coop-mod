# NG4 原生 NPC · N1c（0.11.2）说明

## N1b 之后改什么

N1b 的 ctx 已正确：`n1.context match=1`，NpcManager 可读，`NpcManager+0xCA0` 有 1 个
`NpcSpawnerComponent`，`gate 0x506380 == 1`。但它的 `b301=0`，N1b 代码按
`gate && b301!=0` 选择，所以没触发。

静态确认：
- `comp+0x301` 在全部 .text 里只有 `0x5238E3` 的 `cmp` 一处读，属于 `0x5237F0` 的
  “登记时自动触发”分支；
- `0x507780`（实际 gate→0x502B30→0x502D10→0x502D80）不检查 b301，只检查 0x506380 gate；
- candidate 的 `charset（comp+0x2B0）=0x42`、`state_csid=0xffffffff`、`state68=0`，
  表示 CharacterSet 加载状态机尚未被启动。
所以 N1c **只把选择条件放宽为 `gate==1`**，对唯一候选直接调用原厂
`0x507780(comp)` + `0x507760(comp)`。其余（ctx=[current_entity+0xB0]、NpcManager 列表、
日志、触发时机）都不变。

## 制品

- `dist/Ng4SpawnN1c-0.11.2.zip`：338,671 字节
  - SHA-256 `5EAF3461B9B76B397E55E66F8EFE1E67983F02A6DC4DD342F476A5C998AE781A`
- `build/spawn-n1c/WINMM.dll`：910,336 字节
  - SHA-256 `F5C8898B1AF7DCC27BD6891E46FA0F5C78CDFC3C8519C0831E0F0E520891D384`
- 清单 id `ng4-spawn-n1c`，version 0.11.2。
- 新日志：`<游戏目录>\Ng4Coop\ng4-spawn-n1c.log`

## 操作

1. 关闭游戏；用备份/可丢弃存档。
2. 管理器关闭旧 N1b 0.11.1（及所有旧实验包），只启用 **“NG4 原生NPC · N1c（gate通过即触发 NpcSpawnerComponent）”**。
3. 启动、读存档、进可操作关卡；等自动触发，没自动就按 F8 一次。
4. 观察 5–10 秒，是否出现新 NPC / 角色，或原先缺的濑织模型是否出现。
5. 发回 `<游戏目录>\Ng4Coop\ng4-spawn-n1c.log`，有图请截图。

## 日志判读

N1b 已读出的那段会重现：`n1.context ... match=1`，`n1.manager ... readable=1`，
`n1.list ... count=1`，candidate `gate=1`。N1c 不再输出 `n1.none ... no_eligible_spawner`，
而应出现：

```text
n1.chosen call=... idx=0 comp=0x... calling=0x507780_then_0x507760
n1.triggered ... state68=1 csid=0x... state10=0x0 ...
n1.watch call=... state68=2 ... state10=0x... token=0x...
n1.done ...
```

- `n1.triggered state68=1` → 0x502B30 已启动 CharacterSet 加载；
- 之后 `n1.watch state68=2` 且 `state10` 变非 0 → 0x502D80 已调 builder 生成 Entity；
- 如果 state68 一直1：加载没完成 / 0x50C8A0 需要有效 charset；看 watch。
- 如果 state68=2 但 state10 仍0：回调中 pending 没设成？或 0x502D10 未接上（应看日志）。
- 如果 n1.candidate gate 变为0：这次 gate 不通过，无触发（日志会显示）。
- 若本次崩，会记 `exception.unhandled ... rip_rva=... last_stage=...`，把日志发回。

**注意**：濑织模型缺失是 N1b 未触发时出现的现象。目前不能归因于 N1b，也不保证 N1c 会修复它；
N1c 是第一次真正调用原生 NPC 生成状态机，观察结果为要。
