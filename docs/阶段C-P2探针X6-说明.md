# 阶段C · P2 Probe X6（0.17.1）— binder + HP + canary

## 做了什么（在 X1 稳定基础上）

**没有 weapon hook**（0x608730 绝不碰）。4 个 X1 hook 不变。
clone 成功后（同一 PM hook 线程里）执行：
1. 记录 `x6.snap tag=pre`（P1/P2 的 owner/token/handle/hToken/HP/MaxHP/ba8/state/8050/8054/8058）
2. 把 P2 HP/MaxHP 写成 P1 的 4000（直写 [impl+3C8]/[3CC]）
3. eid = 0x1288A40( [p2impl+0xB10]=wrapper )；调 **binder 0x613860(p2impl+0xBD0, eid)**
4. `x6.snap tag=postbind` + X1ProbePlayer("p2b")（看 owner 是否非0、query/容器是否能读）
5. 把 `[p2impl+0xBA8] |= 0x200000` 设为 **canary**：
   - 唯一会清掉该 bit 的是 `0x56ED30` 内部 0x56EDF8
   - `x6.canary.cleared` 出现 = **0x56ED30 自然被调过**
   - 没出现 = 没有自然 pre-update
6. 之后每次 PM hook（X6PollAfterPM）：canary 已清时每 120 次 PM call 记录一条 `x6.snap tag=post`

## 你需要做的步骤（重要）

1. 关闭游戏；备份/可丢弃存档；只启用 **NG4 P2 Probe X6**
2. 进可操作关卡 → 等自动或 F8 触发（同 X1）
3. 看到复制体出现后，按顺序做（时间日志会有时间戳）：
   - **站住不动约 2 秒**（基线）
   - **移动约 2 秒**（走/跑）
   - **攻击一次**
   - **按 1 / 2 / 3 / 4 或方向键双击**试切武器
   - 结束（尽量不要被打）
4. 把 `<游戏目录>\Ng4Coop\ng4-p2-probe-x6.log` 发我

## 日志要看的行

- `x6.boot.begin` -> `x6.snap tag=pre`
- `x6.hp_set ok=1 p1_hp=4000 p1_max=4000`
- `x6.b10 wfield=... wrapper=... match=1`
- `x6.eid value=... ok=1 eid0=... eid_tok=...`
- `x6.binder.return`
- `x6.snap tag=postbind ...` ← 看 p2.owner 是否从0变成 eid0
- `x6.canary.arm old=... new=...`
- 之后：`x6.canary.wait/cleared`、`x6.snap tag=after_canary_clear/post`

## 判读

| 日志 | 结论 |
|---|---|
| postbind 的 p2.owner 变成非0（= x6.eid.eid0） | binder 成功 |
| `x6.canary.cleared` 出现 | P2 的 0x56ED30 被自然调用 → 它在 scheduler 里 |
| 之后 `x1.probe.query`（p2b）/container 可读 | input handle 生效 |
| 没 `x6.canary.cleared` | P2 没被自然 pre-update → 下一步 X7 在 PM hook 手动调 0x56ED30 |
| 崩了 | 发最后 `exception.unhandled` 行（含 RIP/RVA） |

## 制品

- dist/Ng4P2ProbeX6-0.17.1.zip  (346,987 B) SHA256 3C015C286738211F5074225ED28DCDF3432E16A04F8503090D508BC2F66C3F01
- build/p2-probe-x6/WINMM.dll (932,352 B) SHA256 4B6F707518BF15C9FEC1EBC9C7DEB4DE2D254CBC1083B9F8BF44153931BC9610
- 源 src/Ng4P2ProbeX6; build scripts/build-p2-probe-x6.ps1; LoadProbe exit0
- 无 weapon hook（DLL 中已无 weapon_switch / g_weapon / x1.wp 字符串）；hook.ready count=4


## 0.17.1 追加

- `x6.snap` 的 p1/p2 字段加 `f3dc= f41b= f45a=`（input+0x3dc/41b/45a 起 action13..16 的4字节）。
  这样移动/攻击后 snap 可直接对照 action flags 看 P2 是否响应输入。
- 用 **0.17.1**（0.17.0 已被取代）。
