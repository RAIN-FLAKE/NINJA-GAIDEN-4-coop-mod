# 阶段C · P2 Probe X5（0.16.0）— trampoline 自修复

## X4 的成果（终于进了 weapon hook）

X4 实机 20:58:25 触发成功：
- `x1.wp.hook.late call=2040 ok=1 target=0x7ff621418730 trampoline=0x2a4ffe20000`
- `target_bytes=ff 25 00 00 00 00 70 30 4b e0 fe 7f 00 00 8b f9` → detour 地址 = winmm_self(0x7ffee04b0000)+0x3070 ✓
- **`x1.wp.trace` 已出现 17 条**：
  - call1..16: `who=p2 w=1 mgr=0x445edf54500 page=0 slot=14 changed=1 bypass=1`
  - call138: `who=p1 self=0x4462057a010 w=1 mgr=... page=0 slot=14 changed=1 bypass=0`
- ⇒ P2 旁路工作；P1 第一次要调 trampoline 时崩。

崩溃：`exception.unhandled code=0xc0000005 rip=0x2a4ff808124`
**=`trampoline_bytes` 那 5 字节 e9 的跳转目标**（0x2a4ffe20000+5+disp=-0x617ee1）
日志里 `trampoline_bytes=e9 1f 81 9e ff 56 48 8b ec 48 83 ec 78 48 8b f9`
—— expected `40 55 53 57 41 56 48 8b ec 48 83 ec 78 48 8b f9`。
⇒ 安装后 trampoline 的 **前5字节被改写成 e9**（跳到 0x2a4ff808124，很可能是 alloc ring 一带）；
   从第6字节开始仍是原始字节。P2 的 bypass 不走 trampoline，所以前16次没崩；P1 第一次走就崩。

## X5 改法

- 新 `X1EnsureWeaponTrampoline(where)`：
  - 比较 trampoline[0..15] 与 `g_weapon_hook.original[0..15]`；
  - 如不同：日志 `x1.wp.tramp.repair where=... corrupt=1 bytes=...`（当前16字节）
  - `memcpy(trampoline, original,16)`，重新 `PutAbsJump(trampoline+16, target+16)`，FlushInstructionCache
  - 再读回比对，`x1.wp.tramp.repair.result where=... same=1`
- 安装成功后立刻修一次 `after_install`；每次调 trampoline 前再检查 `pre_call`；
  如果仍不相同 → log `x1.wp.tramp.abort ... still_corrupt` 并**不调用** trampoline（避免再次崩溃）。
- 其余同 X4：延迟安装 weapon hook、X1探针、P2克隆、N1d、P2旁路、trace。

## 操作

1. 关闭游戏；备份/可丢弃存档；只启用 NG4 P2 Probe X5（关闭旧包）。
2. 进可操作关卡 → 自动/F8 触发 → 出现复制体+太兰后按 1/2/3/4 + 方向键双击。
3. 发回 `Ng4Coop\ng4-p2-probe-x5.log`。

## 判读

- 启动 hook.ready count=4；触发后 x1.wp.hook.late ok=1
- **看 `x1.wp.tramp.repair after_install corrupt=1` / `.result same=1`**
  - 若 next `x1.wp.trace who=p1` 后出现 `x1.wp.after ... w_before=1 w_after=? page/slot` 且不崩 → trampoline修复成功！
- 若每次 P1 call 都出现 repair → 有东西在反复改写 trampoline（需要另查）
- 若 `tramp.abort ... still_corrupt` → 修复后仍不对（会返回而不崩）

## 制品

- dist/Ng4P2ProbeX5-0.16.0.zip  347,073 B ; SHA-256 `87B33ECBBE0E3DC539E991F723082E0F158F951409C78BCF5EF4BE882EA266E0`
- DLL SHA-256 `2B30E9B87593B7F5A541BE469C5AD435AF8924B4C6D721B0A07BF3824C568CCE`
- 源 src/Ng4P2ProbeX5；build scripts/build-p2-probe-x5.ps1；selftest PASS；LoadProbe exit0
