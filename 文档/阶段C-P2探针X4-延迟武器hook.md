# 阶段C · P2 Probe X4（0.15.0）— 延迟安装 weapon hook（修 X3 闪退）

## X3 闪退证据

X3 日志最后一条：
`exception.unhandled code=0xc000001d address=0x7ff62141873a rip=0x7ff62141873a rip_rva=0x60873a last_stage=12(pm.after_original) hooks_disabled=1`

Windows Application Error:
- Faulting module NINJAGAIDEN4-Steam.exe
- Exception code 0xc000001d (illegal instruction)
- Fault offset 0x60873a

0x60873a = 0x608730 + 0xA → 落在我们 14 字节 `FF25` 绝对跳转的 detour 地址字段中间。
X3 日志 **0 条 x1.wp.trace**，所以第一次进 0x608730 就死在补丁字节上（没进 detour）。
=> 原因不是 0xA15A0（X2 已去掉），而是 **在启动早期装 0x608730 hook 这件事本身/时机**。

## X4 改法

- **启动时不再安装 0x608730 的 weapon hook**（只装 X1 已证明可用的4个 hook：PM、entity register、factory、allocator）。
  启动日志: `hook.ready count=4 ... weapon_trace=late_after_trigger ...`
- 等 X1 的触发发生（`RunN1Attempt`: 内存探针 → P2模板克隆之后），**在同一个线程里才调用 InstallHook(0x608730)**：
  `x1.wp.hook.late call=... ok=1 target=... trampoline=...`
- 同时打印 target 前后 16 字节 / trampoline 前16字节 hex：
  `x1.wp.hook.late.target_bytes=...`
  `x1.wp.hook.late.trampoline_bytes=...`
  → 如果仍崩，能直接从字节判断是补丁/跳板问题。
- 其余同 X3/X1：探针、P2模板克隆、N1d NPC、x1.wp.trace、P2 bypass。
- 注意：触发之前 `x1.wp.trace` 基本不会出现（hook 还没装），这是预期。

## 操作

1. 关闭游戏；备份/可丢弃存档。
2. 管理器只启用 **NG4 P2 Probe X4**（关闭 X1/X2/X3/N1d 旧包）。
3. 启动 → 读档 → 进可操作关卡 → 等自动或 F8 触发。
4. 若此时仍未崩：出现复制体+太兰后按 1/2/3/4 + 方向键双击，看主角武器切换是否恢复。
5. 发回 `Ng4Coop\ng4-p2-probe-x4.log`。

## 判读

- 启动：`hook.ready count=4`（正常）
- 触发后：`x1.probe...` → `x1.p2clone...` → `x1.wp.hook.late ... ok=1`
- 然后应出现 `x1.wp.trace who=p1/p2 ...`、`x1.wp.bypass ... skipped=1`、`x1.wp.after ...`
- 若 `x1.wp.hook.late` 后立刻 exception code 0xc000001d/其它，把日志和 `target_bytes`/`trampoline_bytes` 发我。
- 若启动就黑/闪退而 **没到 x1.probe** → 那就不是 hook 而是别的东西；再看 log 最后一行。

## 制品

- dist/Ng4P2ProbeX4-0.15.0.zip  346,215 B
  SHA-256 `77721A43EF877D60EE842EC5F93ED3DDCA9CF0EEBE409F835DD5A763A230292B`
- DLL SHA-256 `1F6E485ABA1DC407C47D1D3B58C1BFE014EF3E175D12196FB70974D79052CB5F`
- 源: src/Ng4P2ProbeX4；build: scripts/build-p2-probe-x4.ps1
- selftest PASS，LoadProbe exit0
