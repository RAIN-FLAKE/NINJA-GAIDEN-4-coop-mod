# 阶段C · P2 Probe X7（0.18.0）— 用 P2 自己的 EntityId 绑 binder

## X6 实机结果（0.17.1）

- binder 成功：postbind p2.owner=0x386520b3a00 token01000007 handle same（= P1 pre 值，**与 P1 相同**）
- `x6.hp_set ok=1`（4000/4000）
- canary arm old=0 new=0x200000 → **call=1801 就 cleared** → 0x56ED30 确实自然调了 P2
- binder 后 P2 的 w50/w54/w58 从0→1（与 P1 同），之后 w54 与 P1 分歧（p1=2/p2=4, p1=6/p2=3 …）
- f3dc/f41b/f45a 全时刻与 P1 完全相同；state 大体同步（个别点 P1 变 P2 没变）
- 无 exception、无崩溃；但用户观感：**武器切换仍不对、复制八云仍同步我的动作**

### 根因推断

`x6.eid`（`0x1288A40([p2impl+0xB10]=wrapper)`）返回 `eid0=0x386520b3a00 tok=01000007` =
**P1 的旧 identity**，并不是 P2 自己：
  X6 log `x1.p2clone.entity ... id_store=0x38672300d00 id_token=0x01010ef2` ← 这才是 P2 自己的。
因 P2 与 P1 owner 相同 → input 处理走同一 identity/上下文 → 动作同步（f3dc 一致）。

## X7 改法（仅一处）

- 新增 `g_x7_p2_entity = new_entity`（在 RunP2TemplateClone 里存）
- binder 的 eid 参数 改用一个局部 struct：
  `{ store = [new_entity+0xC0], token = [new_entity+0xC8] }` （= P2 自己的 EntityId）
- 保留 X6 的 HP=4000、canary、x7.snap（含 f3dc/f41b/f45a）、x1.probe p2b。
- 旧 `0x1288A40(...)` 只做日志对比（x7.eid.own 里显示 old值）
- 仍无 0x608730 hook（4个X1 hook）

## 要看的日志

- `x7.eid.own entity=... store=... token=... (old0x1288a40=...)`
  → store 应= 0x38672300d00 (本次运行), token=0x01010ef2；并应与 `x1.p2clone.entity` 一致。
- `x7.snap tag=postbind ... p2{owner=... tok=...}` → owner=那是 P2 自己 store，tok 不是 01000007 而应是 01010ef2
- `x7.canary.cleared` → 0x56ED30 仍自然调
- 之后 `x7.snap tag=post` 看 f3dc/f41b/f45a 是否还跟 P1 完全一样；state/w54 是否开始不同。
- 若 p2 owner 没变/值不对或崩溃 → 看 x7.eid.own 与 exception。

## 制品

- dist/Ng4P2ProbeX7-0.18.0.zip (346,975 B) SHA256 55606A980FD467F4948A8B93B831F7E952D9253D4853B9F97354770321916F6B
- build DLL SHA256 E18A5D628D69F2BD91DBEA992BD002E20295640078A5F37C4088B055949FF7E2
- LoadProbe exit0; 无 weapon hook 字符串。
