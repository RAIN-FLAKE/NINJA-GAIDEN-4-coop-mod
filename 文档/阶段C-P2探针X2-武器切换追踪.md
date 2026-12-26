# 阶段C · P2 Probe X2（0.13.0）— 武器切换追踪 + P2 旁路

## 相对于 X1 的新增（只加一个 hook + 一个开关）

- 新 AOB rule：`x1_weapon_switch`，expected RVA `0x608730`，pattern
  `40 55 53 57 41 56 48 8B EC 48 83 EC 78 48 8B F9 48 8B 89 10 0B 00 00`
  （已在 .text 唯一验证）。hook steal 16 字节（到 0x608740，mov rcx,[rcx+0xb10] 之前）。
- **`x1.wp.trace`**：每次 0x608730 调用记录
  `call= who=p1/p2 self= w= mgr= page= slot= changed= bypass=`；
  调用原函数后再记录 `x1.wp.after ... w_before= w_after= page_before= page_after= slot_before= slot_after= mgr=`。
  只在 changed / 前16次 / 每500次打印，不会刷屏。
- **P2 旁路默认开启**：当 `self == P2 impl`（由 P2 克隆成功时记录）时，**不调用原 0x608730**，
  直接 return；日志 `x1.wp.bypass ... w_before= skipped=1`。
  目的：验证“P2 也跑同一个武器切换/共享 manager”是否就是 P1 只能切 1、2 的根因。
- X1 原有内容全都照旧：`x1.probe.*` 内存探针 → `x1.p2clone.*` P2 模板克隆 → `n1.*` 太兰/N1d NPC。
- `hook.ready count=5`（之前4）。
- 日志：`<游戏 dir>\Ng4Coop\ng4-p2-probe-x2.log`

## 这次测试该做什么

1. 关游戏；**备份/可丢弃存档**；关闭 X1/N1d 等旧包，只启用 X2。
2. 启动 → 读存档 → 进可操作关卡站住 → 等自动/F8 一次（与 X1 一样）。
3. 看到八云复制体 + 太兰出现后：
   - 依次按 **1 / 2 / 3 / 4**（主武器四向）
   - 再按 **方向键双击** 切黑龙丸/镰刀
   - 观察主角是否恢复四把主武器 + 双键附加武器正常切换。
4. 保存 `Ng4Coop\ng4-p2-probe-x2.log`，有图就发图。

## 判读

- 启动：`aob.summary ... gate=PASS`，`hook.install name=weapon_switch rva=0x608730 ... status=OK`，
  `hook.ready count=5 ... weapon_trace=1 weapon_bypass_p2_default=1`，
  `spawn.aob.ready rules=6 all_unique=1`。
- 首次触发：`x1.wp.config p2_wrapper=... p2_impl=... bypass_default=1`。
- 按 1/2/3/4 时看：
  - 是否出现 `x1.wp.trace ... who=p1` 和 `who=p2` 成对的 calls（X1 之前没有 trace，这次才有）
  - P2 调用是否有 `x1.wp.bypass ... skipped=1`
  - P1 的 `x1.wp.after ... w_before=... w_after=... page/slot` 是否按预期变化。
- **判定成功**：P1 能重新切 4 把主武器 + 双键附加武器正常（旁路 P2 的共享写入后）。
  若仍不行：看 P1 每次按下的 `w_before->w_after` 和 page/slot，判断是解锁/状态还是别的原因。
- 附带观察：P2 被旁路后，它的武器是否停在当前槽（应该停在一个值，不再影响 P1）。

## 注意事项

- 同 X1：一次触发先探针→P2模板克隆→N1d NPC。P2 旁路只在克隆后生效。
- 新 AOB rule 若在实机 `spawn.aob.ready` 里失败会 abort（`spawn.abort reason=route_aob_not_unique`）——
  那是 AOB 问题，非逻辑问题。
- 仍不读任意外部进程内存，修改只在本游戏进程。

## 制品

- 源：`src/Ng4P2ProbeX2/{x2_core.cpp,x2_core.hpp,winmm_x2.cpp}`
- 构建脚本：`scripts/build-p2-probe-x2.ps1`
- dist/Ng4P2ProbeX2-0.13.0.zip（345,205 B）
  SHA-256 `CA8617CCB74058CB7F59724401BF454D0395F2F0630FDE3EA60CBC153B8B8355`
- build/p2-probe-x2/WINMM.dll（927,232 B）
  SHA-256 `7824870EADAFBFE2A2AA57FA2EC5A159ADCAC2C014F8AE87F7A587AB58FDB84B`
- 完整 build：AOB selftest PASS main=14 aux=3；LoadProbe exit0。
