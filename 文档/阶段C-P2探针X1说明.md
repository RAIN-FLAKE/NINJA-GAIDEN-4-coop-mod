# 阶段C · P2 Probe X1（0.12.0）说明

## 目的（一次触发，做三件事）

X1 在 N1d 已验证的框架上追加两类逻辑；同一包同一触发点按顺序执行：

1. **只读内存探针** `x1.probe.*` —— 把静态遗留下来的关键卡点一次性读出来。
2. **玩家模板 P2 候选** `x1.p2clone.*` —— 调 `0x12DA2B0(ctx, 0x12BF3C0(PM+0x38))` 生成第二份玩家模板，
   **不写 PM+0x2238/0x2240**；随后沿用 B5 验证过的 `0x1284070` aux → Transform setter 复制位置/旋转。
   （B5 已证明这种克隆可见，但现在仍与主角同步输入。）
3. **N1d 原生 NPC 路径**（`n1.*`）—— 原来已验证的 NpcManager → NpcSpawnerComponent 独立NPC（太兰）。

> 这包不是“把 P2 做成了”。它同时验证：现在能做出的第二个身体（模板克隆）是否还成立，和把
> “输入来源 / 大索引 / 输入对象 / PM+0xC8” 等内存问题一次读清。

## 触发（和 N1d 一样）

- 启动并进入**可操作关卡**后：token/ctx 变化自动 arm，等 120 次 PM 回调后触发。
- 没自动就关卡内按 **F8 一次**（**不要在标题画面按**）。
- 每进程只触发一次：先探针，再 P2 模板克隆，再 N1d NPC。

## 一次性内存卡点清单（从 x1.probe 日志读）

| 卡点 | 日志字段 | 静态预期 / 判断 |
|---|---|---|
| Pl0000Impl 定位 | `x1.probe.player ... impl=... impl_ok=1` | wrapper vtable → [wrapper+0x28]=impl；impl vtable 应为 `0x2156D80` |
| HP 校验 | `hp=%d maxhp=%d` | 应读到合理正数（例 100附近 / 上限） |
| PM+0xC8 | `x1.probe.pm ... pm_c8=0x...` | 之前证明 PM代码区无 this+0xC8 访问；这一行直接实测 |
| 输入对象 | `x1.probe.input input=... owner_id=... owner_token=...` | input=impl+0xBD0；owner EntityId 来自 +0x4E8/+0x4F0 |
| handle | `handle_ptr=... handle_token=...` | input+0x4F8 的 qword / +0x500 的 dword（index24+gen8 格式） |
| 两个索引常数 | `idx_2925410=0x%08x idx_29286c0=0x%08x` | 静态是 0x02586FF8 / 0x000D7010；看内存实测是否一致 |
| 容器计数 | `x1.probe.container ... begin= end= count=%llu fits=%d` | 调用 0x1271390(input+0x4F8) 得容器；**fits=0 → 大索引模型可能错，是里程碑答案** |
| 容器样本 | `x1.probe.container.slice i=0..3 q=...` | 容器前几个指针样子 |
| 输入三组 flags | `x1.probe.flag action=13/14/15/16 f3dc/f41b/f45a` | 对应我们证明过的 0x3DC/0x41B/0x45A 数组 |
| 克隆后 P2 | `x1.p2clone.*` + `x1.probe.head tag=p2` | new_entity / resolved / pl0000 / HP / input 地址；与 p1 对比 |

`0x2925410` 的 dword 是静态证明的索引值，`0x12739F0` 的实现是 vector 下标访问（edx→[rcx+edx*8]）。
本包 `x1.probe.container` 的 count 与 fits 会第一次在线回答“这个 index 到底对不对/容器多大”。

## 关键日志判读

- `aob.summary ... gate=PASS`、`hook.ready count=4 ...`——正常装上。
- `x1.probe.player ... impl_ok=1 hp=... maxhp=...`——HP 字段现场校验成功。
- `x1.probe.container ... count=... fits=0/1`——**最重要**。
- `x1.p2clone.begin ...` → `x1.p2clone.return new_entity=0x... same_as_current=0` → `x1.p2clone.entity ...`
  → `x1.p2clone.pl0000 ... vtable_ok=1` → `x1.p2clone.done`。
- `n1.*` 行 = N1d 原有路径结果。
- 如果想看“新 P2 有没有自己的 HP/input”：`x1.probe.head tag=p2`、`x1.probe.input tag=p2`。

## 制品

- dist/Ng4P2ProbeX1-0.12.0.zip（343,960 bytes）
  SHA-256 `F82A45EAFDAEA2F102407D477B873EA73DF47EC9CD697374E1F821E6B7CD646D`
- build/p2-probe-x1/WINMM.dll（924,160 bytes）
  SHA-256 `A44D1183784B185EA617C4928DD5F04E6DCD4D1EABE99CEBD42B0175D96AA155`
- 源：src/Ng4P2ProbeX1/{x1_core.cpp,x1_core.hpp,winmm_x1.cpp}
- 构建脚本：scripts/build-p2-probe-x1.ps1
- 日志：`<游戏目录>\Ng4Coop\ng4-p2-probe-x1.log`

## 自测

- 完整 build：AOB scanner selftest **RESULT PASS main=14 aux=3**，打包成功。
- Host LoadProbe（同目录 WINMM.dll）：timeGetDevCaps=0, begin=0,end=0,sound=1, **exit=0**。
- -Wall -Wextra clean（build 成功）。

## 操作（重要）

1. 关闭游戏；**使用备份或可丢弃存档**。
2. 管理器里关闭旧包（N1d 等），**只启用 X1**，应用。
3. 正常启动、读普通存档、进入可操作关卡后站住。
4. 等自动触发；没出现就关卡内按 **F8 一次**。
5. 等 5–10 秒，看第二个身体/太兰是否出现，截图。
6. 发回 `<游戏目录>\Ng4Coop\ng4-p2-probe-x1.log`。

若崩溃：发最后日志行 / 异常地址。这次同 trigger 做了 P2 克隆 + N1d NPC 两个写入测试，最坏会崩——这是可接受的验证层。
