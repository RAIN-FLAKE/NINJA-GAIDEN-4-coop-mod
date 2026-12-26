# NG4 原生 NPC · N1 原型（0.11.0）说明

## 是什么

这条路线**不是克隆玩家**：不调用 `0x12DA2B0` 直接建玩家模板，不复制玩家 Transform，不写 PM。
它走游戏自身为关卡 NPC 准备的原生生成系统：

```text
ctx = 0xF17EA0(PM)
NpcManager* = 0x5231A0(ctx)                     // app::npc::NpcManager
  vector<EntityId> = NpcManager+0xCA0..+0xCA8
  per id: 0x1272880(&id,1) → 0x1282840(&id, 0x214E5B0, 0)
          → NpcSpawnerComponent*
  gate = 0x506380(component)
  选 b301!=0 && gate==1 的组件
  → 0x507780(component)  // gate → 0x502B30 → 0x5029B0(state+0x68,1)
  → 0x507760(component)  // 再调 0x502B30 保证 CharacterSet 已设
```

`0x502B30` 是 CharacterSet 状态机：设置 `[state+0x30]=id`，状态 `state+0x68` 从 0 置 1 并开始
加载，完成后的回调 `0x502AA0` 置 2；若 pending (`state+0x34`)，回调会直接调 `0x502D80`
→ `0x12DA2B0`。所以这一步只是用原厂方法启动游戏自己的 NPC 生成流程。

**不会**自动修改任何游戏状态位；只有 gate 已为真的已有 spawner 才会触发。
它不注册新的 spawner、不改 EntityId 列表、不改 PlayerManager。

## 制品

- `dist/Ng4SpawnN1-0.11.0.zip`：338,570 字节
  - SHA-256 `1486CB406D2D67C63FEB0434B6386F048DDA357898A5530858E0F64662E745DE`
- `build/spawn-n1/WINMM.dll`：909,824 字节
  - SHA-256 `ECD8840079F07E1C00BCDBDE03D1BC6F0E1BB742B7F40BDDD14A55CDB4F7D5B7`
- 清单 id `ng4-spawn-n1`，version 0.11.0。
- 新日志：`<游戏目录>\Ng4Coop\ng4-spawn-n1.log`

## 操作

1. 关闭游戏；**用备份或可丢弃存档**。这仍是实验包，可能崩溃。
2. 管理器关闭之前所有实验包（B5–B10），只启用 **“NG4 原生NPC · N1（NpcManager→NpcSpawnerComponent 原厂生成）”**，应用。
3. 正常启动，读取普通存档，进入**可操作关卡**后站住。
4. 等自动触发；如果 1–2 秒没触发（`spawn.arm` 后约 120 次 PM 回调），在关卡里按 **F8 一次**。
5. 触发后看画面 5–10 秒：是否有新 NPC / 新角色出现（不一定是八云，应该是当前关卡
   NpcSpawner 设定的角色）。
6. 发回 `<游戏目录>\Ng4Coop\ng4-spawn-n1.log`，有画面给截图。

## 日志怎么读

```text
diag.session.start build=N1 spawn_probe_version=0.11.0
hook.ready count=4 read_hooks=1 spawn_n1_enabled=1 ...
spawn.baseline/arm/trigger ...        // 同 B5 的触发时机
n1.begin call=... pm=... current_entity=...
n1.context call=... ctx=0x... ctx_ok=1
n1.manager call=... ctx=... manager=0x... readable=1
n1.list begin=0x... end=0x... cap=0x... bytes=... count=... vec_ok=1
n1.id idx=0 qword=0x... token=0x...
n1.candidate idx=0 entity=0x... comp=0x... b300=... b301=... b302=...
             charset=... charset2=... state68=... state_csid=... pending=...
             gate=1 state_id=0x... state_idtoken=0x...
n1.chosen call=... idx=... comp=... calling=0x507780_then_0x507760
n1.triggered ... state68=1 csid=... state10=0x0 ...
n1.watch call=... state68=... csid=... state10=... token=... pending=...
n1.done call=... scanned=... gate_true=... chosen_idx=...
```

### 判读

- `n1.manager ... readable=0` / `n1.abort reason=npc_manager_null_or_unreadable`：B5 的 ctx
  不能用于 NpcManager 查找（或该场景没有注册 manager）；看 `n1.manager`。
- `n1.list ... count=0`：当前关卡没有已登记的 NpcSpawnerComponent（或未到可用的时机）。
- `n1.candidate ... gate=1` 存在 → 被选中；看 `n1.triggered state68=1` 后 `n1.watch`
  是否出现 `state68=2` 且 `state10` 变为非 0：这就是原生生成完成的证据。
- `n1.none ... reason=no_eligible_spawner`：有元素但没有 `gate=1 && b301!=0` 的组件；
  看每个 `n1.candidate` 的 b301/b302/state68/gate 值（gate 0 是游戏自己拒绝本帧生成）。
- 触发后 `state68` 一直 1/0：CharacterSet 数据加载没有完成，或要等更久；看后续 watch。
- 如果触发后没有新 NPC 但 state 2 且 state10 非 0，可能生成了但模型/位置不显眼；
  需要日志和画面定位。

构建：`RESULT PASS main=14 aux=3`；`-Wall -Wextra` 无警告；LoadProbe exit 0。
本轮仍只有静态依据，尚未实机。
