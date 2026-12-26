# 阶段C · P2 Probe X8（0.19.0）— hook 0x6AFD70 输入隔离（第一次实机）

## X8 是什么
- 在 X6 成功基础上的第5个 hook：`0x6AFD70` (steal22 到0x6AFD86)，DINPUT-free。
- detour: 先 `g_x8_afd70_tramp(table,dt)`（原逻辑），
  若 override 已开 且 table==p2impl+0x10C8 (p2 input+0x4F8) →
  将 P2 的 action table 63 个 entry 的 +0x14/15/16/17 清0（两个 vector [+0x48],[+0x60] 都清）。
- 时间线：clone 成功 (`x8.arm` 设 switch_at=call+120，约2秒后) → `x8.override.enabled` → 开始清 P2 flags。
- 其他完全同X6：HP=4000、binder 0x613860 用0x1288A40(wrapper)、canary、x8.snap、x1.probe p2b。**仍不碰 0x608730**。

## 测试步骤（请严格按顺序，一次做完）

1. 只启用 X8 0.19.0；进关卡 → 等 clone出现。
2. **clone 出现后先原地不动 2~3 秒**（等一下让 x8.override.enabled 自己打开；可看日志时间）。
3. 然后依次做（每步之间尽量留 1 秒）：
   - 移动 2 秒（看：P1应动；**P2 应不动**）
   - 攻击一次（看：只有P1攻击？）
   - 按 **1**，等1秒
   - 按 **2**，等1秒
   - 按 **3**，等1秒
   - 按 **4**，等1秒
   - 再做一次方向键切换（你平时用的）
   - 站 1 秒 → 结束
4. 发回 `Ng4Coop\ng4-p2-probe-x8.log`

**请告诉我：override 后 P2 是不是不动了？P1 的武器切换这次是否正常（1→2→3→4）？**

## 关键日志

- `hook.install name=x8_action_flags rva=0x6afd70 stolen_bytes=22 ... status=OK`
- `hook.ready count=5 ... x8_action_flags_override=1`
- `x8.arm switch_at=...`
- `x8.override.enabled call=...`
- `x8.override call=... p2hit=1 nz48=... nz60=...`（nz=清除前非零数量；若 nz48=0 则flag本来0/被别处写）
- `x8.calls total=... p2hit=... override=1`
- `x8.snap tag=x8_override_on` / `x8.snap tag=post` 的 P1/P2 f3dc f41b f45a（期望 P2 的变全0）
- 若崩：`exception.unhandled` RIP/RVA

## 判读

| 看到 | 结论 |
|---|---|
| override 后 P2 的 f3dc/f41b/f45a 全0 且人眼确认 P2 不动 | X8 生效 -> per-instance 输入隔离入口成立 |
| 仍和P1同 | override 没生效（位置错/另有 writer）|
| P2不再动后 P1 的 w54 序列正常(1→2→3→4) | “共享输入双消费”假设成立 → 武器错号次生 |
| P1 w54 仍乱 | 武器问题另有根因 |
| 崩 | exception RIP |

## 制品
- dist/Ng4P2ProbeX8-0.19.0.zip  SHA256 4B9DAFB13E680BD1C8EC08203FC18A62EB26261053EA2F3D86A881FB5F2AD9A9 (bytes 347,947 )
- build DLL SHA256 FDA32DC81E024B4C1DEFF2A4C7BC3068E4B3873C0C939F74DB2A4CA3FC27896B (933,888 B)
- LoadProbe exit0
