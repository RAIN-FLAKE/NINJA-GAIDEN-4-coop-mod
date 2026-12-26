# NG4 原生 NPC · N1b 修正版（0.11.1）说明

## 为什么有 N1b

0.11.0 在加载末段闪退：N1 把 B5 的 builder ctx（0xF17EA0(PM)）传给了 `0x5231A0`，
但该函数要求的是另一种用于 NpcManager 类型查询的上下文，导致
`0x1023760` 哈希表查找在 `0x1023776` 访问违例（`c0000005`）。

已从静态链确认正确上下文来自 owner Entity 的 `+0xB0`：

```text
0x1283270(component) → [component+0x18] = owner Entity* → [Entity+0xB0]
```

这个基类 owner 子对象由 0x1281360/0x1B7AF20 初始化（NpcSpawnerComponent 与
BehaviorComponent 共用）。N1b 从 `current_entity+0xB0` 读这个上下文，并调用
`0x1283270(currentBehaviorComponent)` 做一致性校验（`n1.context ... match=1`）。

其余 N1 流程完全不变：`0x5231A0(ctx)` → NpcManager → +0xCA0 vector<EntityId> →
0x1272880 → 0x1282840 → NpcSpawnerComponent → gate 0x506380 → 0x507780+0x507760。

## 制品

- `dist/Ng4SpawnN1b-0.11.1.zip`：338,701 字节
  - ZIP SHA-256 `FA04889A3C9049FDA720D5922F539450AB34D9A22BD432E8B52BE6894504E0E7`
- `build/spawn-n1b/WINMM.dll`：910,336 字节
  - DLL SHA-256 `4CFA76E2AC61AF88F228D84A37A6C193589FD7F22F25580A061A94E0C76FC3AB`
- 清单 id `ng4-spawn-n1b`，version 0.11.1。
- 新日志：`<游戏目录>\Ng4Coop\ng4-spawn-n1b.log`

## 操作

1. 关闭游戏；用备份/可丢弃存档。
2. 管理器关闭旧 N1 0.11.0（及之前所有实验包），启用 **“NG4 原生NPC · N1b（修正上下文：Entity→0xB0→NpcManager→NpcSpawnerComponent）”**，应用。
3. 正常启动，读普通存档，进入可操作关卡后站住；等待自动触发，没自动就按 F8 一次。
4. 观察 5–10 秒，是否有新 NPC / 新角色出现（不一定是八云）。
5. 发回 `<游戏目录>\Ng4Coop\ng4-spawn-n1b.log`，有图请截图。

## 新增/关键日志

```text
n1.context call=... behavior=0x... ctx_behavior=0x... ctx_entity_b0=0x...
            match=1 ctx_use=0x... ctx_ok=1
n1.manager call=... manager=0x... readable=1
n1.list ... count=... vec_ok=1
n1.id idx=... qword=... token=...
n1.candidate idx=... comp=... b300=... b301=... b302=...
             charset=... state68=... gate=1 ...
n1.chosen ... -> 0x507780/0x507760
n1.triggered ... state68=1 ...
n1.watch ... state68=... state10=... ...
```

- 若 `n1.context ... match=0` 或 `ctx_ok=0`：说明 0xB0 路径仍不是正确上下文，止于此处。
- 若 `n1.manager readable=0` / abort：manager 返回空或不可读。
- `n1.list count=0`：该关卡没有已登记的 NpcSpawnerComponent。
- `n1.none ... reason=no_eligible_spawner`：有组件但 gate==0 或 b301==0；看 candidate。
- 成功候选触发后 `n1.watch` 出现 `state68=2` 且 `state10` 非0 → 原厂生成完成。
- 触发后游戏崩：会记 `exception.unhandled ... last_stage=...`（本次已确认stage只看n1.*）。
