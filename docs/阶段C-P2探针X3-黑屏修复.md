# 阶段C · P2 Probe X3（0.14.0）— 修复 X2 黑屏

## X2 黑屏的根因（从实机日志）

2026-12-25 20:49 / 20:51 两次启动，X2 日志显示：

- aob gate=PASS、`hook.install ... weapon_switch rva=0x608730 status=OK`、`hook.ready count=5`
- 之后有 pm.enter/pm.state、diag.summary pm_calls=517
- **`x1.wp.trace` = 0 条**（X2 整个日志 277 行）
- 然后日志停在 20:51:31（进程被任务管理器结束）

⇒ hook 已经装上，但第一次真正进 `HookWeaponSwitch` 时，**在第一条 Infof 之前就挂住了**。
在 Infof 之前唯一危险的动作是：hook 内调用 `X1GetWeaponManagerForLog` → `0xA15A0(self)`。
原 0x608730 只会在过了一串状态检查之后才调它；我们放在 hook 入口无条件调用，在早期未初始化状态会出问题。

## X3 修复

- **武器 hook 不再调用任何游戏函数**（没有 0xA15A0、没有 0x1288a30、没有任何 getctx）。
- hook 只做：++计数 → SafeRead `self+0x8054` → Infof → 调 trampoline → SafeRead 再 Infof。
- context 改为：**X1 探针已经成功用 0x1271390(input+0x4F8) 得到的 ru 值缓存**到 `g_x1_ctx_known`；
  `/ 或 N1 的 ctx` 也写进去。仅当 context 已缓存，才从 context 的 [ctx+0x10] 指针数组读 manager、page、slot。
  （不会再在早期 call 0xA15A0）
- 其余行为全部与 X2 相同：X1 内存探针 → P2 模板克隆 → N1d NPC；x1.wp.trace 记录 who=p1/p2、
  w/mgr/page/slot（context 已知后）以及 before/after；P2 默认旁路 0x608730 的调用。

## 操作

1. 关闭游戏；**备份/可丢弃存档**；
2. 管理器里关闭 X2、X1、N1d、B 系列等所有旧包，只启用 **NG4 P2 Probe X3**，应用；
3. 正常启动。若看到标题/读档正常、进可操作关卡后：
   - 等自动 / 关卡内按 F8 一次触发；
   - 出现八云复制体+太兰后按 **1/2/3/4**、方向键双击看主角武器切换是否恢复；
4. 发回 `<游戏目录>\Ng4Coop\ng4-p2-probe-x3.log`。

## 日志判读

- `hook.ready count=5 ... weapon_trace=1 ...`
- `x1.wp.config.x3 no_game_calls_in_hook=1 ctx_cached_only=1`
- 如正常：会出现 `x1.wp.trace call=... who=p1 self=0x... w=... mgr=0x... page=... slot=...`
- P2 旁路：`x1.wp.bypass ... skipped=1`
- 若 X3 仍黑屏：说明问题不在 0xA15A0，而在 hook/trampoline 本身（下一版将改成仅触发后再装 hook / 或去掉 hook 先只做 X1）。
- 其它：`x1.probe...`、`x1.p2clone...`、`n1...` 同 X1。

## 制品

- dist/Ng4P2ProbeX3-0.14.0.zip  345,284 B
  SHA-256 `3425017B68BA80405D6B0176D423FEF8D8D3705FC44716DB80FD24DA1ADDD7C3`
- build/p2-probe-x3/WINMM.dll 927,232 B
  SHA-256 `7AF9D3E87333D31424DB5315AB3960FBEEFD142522B6F545780C8B31BF3564EE`
- 源: src/Ng4P2ProbeX3；build: scripts/build-p2-probe-x3.ps1
- selftest PASS main=14 aux=3; LoadProbe exit0
