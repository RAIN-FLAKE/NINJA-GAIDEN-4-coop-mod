# NG4 原生 NPC · N1d（0.11.3）说明

## 这一轮静态确认了什么

N1c 日志证明：`state68 0→1→2`、`state+0x10` 出现新 EntityId `(0x46888c5fc00,0x01010ef2)`，随后
被 `0x502AF0` 回调经 `0xB6DAA0` 清0。所以 spawn 状态机与 builder 执行过。

之后做静态：
- `0x50C780` 返回的是 `0x79E9C0 → 0x6B6B20` 得到的 16B 不透明 handle（空值回退到
  0x21914C0 的全零块），不是带坐标的大模板；
- 从 `0x12DA2B0` 可达 279 函数：无 0x1273990/0x1273930/0x1272b70/0x1276040/0x1275f60；
- 从 `0x502D80` 可达 293 函数：同样没有任何 Transform setter；
- builder 之后没有别的位置设置；`0x502D80` 只写 EntityId、注册两个 callback、调
  `0x4ED680(state+0x48,newEntity)`。
- `0x1284070` = `[Entity+0x750]` 的通用 aux getter（无类型检查；B5 的同一个链）。

结论：**很可能是像 B2/B5 一样的默认零坐标/错误位置问题，生成后看不见，2–4 秒后被清理。**
N1d 直接给这次怀疑做“诊断 + 修正”：当 state10 非0，解析新 Entity，读它的 vtable/aux/
Transform，并把当前 player 的 position+rotation 复制给它。

## N1d 做什么（在 N1c 之上加）

- 仍然：ctx=[current_entity+0xB0]，NpcManager、list、gate、0x507780/0x507760（同 N1c）。
- `n1.watch` 第一次看到 `state10 !=0` 时：
  - 用这个 EntityId 调 `0x1272880(&id,1)` → NPC Entity*；
  - log `n1.spawned ... vtable_rva=... entity=...`；
  - 读 `[entity+0x750]` → aux；用 B3 的 aux→holder(+0x118)→state(+0x28) 读 dst_state；
  - 读 current player 与 spawner entity 的 aux/state；
  - log `n1.spawned.transform ... dst_ok=... player_ok=... spawner_ok=...` 和
    `n1.npc.before ... pos_bits=... rot_bits=...`（npc/player/spawner 各一行）；
  - 若 dst_state 与 player_state 有效：用 B5 验证过的 `0x1273990`/`0x1273930` 把
    `player_state+0x80/+0x90` 复制到 `aux+0x110`，log `n1.position.copied` 与
    `n1.npc.after ... pos_bits=...`。
  - 否则 log `n1.position.abort ...`（看缺的是哪些 state）。

## 制品

- `dist/Ng4SpawnN1d-0.11.3.zip`：340,029 字节
  - SHA-256 `EC338B5B5B809B751DE6C205069D5D34A64645B035B5F945F2CAD2901F94510F`
- `build/spawn-n1d/WINMM.dll`：914,432 字节
  - SHA-256 `38148655A9076627246690360D8C9D8C8E99961A0871A00B11287976585ED14A`
- 清单 id `ng4-spawn-n1d`，version 0.11.3。
- 新日志：`<游戏目录>\Ng4Coop\ng4-spawn-n1d.log`
- 构建 PASS main14 aux3；`-Wall -Wextra` 无警告；LoadProbe exit0。

## 操作

1. 关闭游戏；用备份/可丢弃存档。
2. 管理器关闭 N1c 0.11.2（及所有旧包），只启用 **“NG4 原生NPC · N1d（N1c + 出生Entity Transform探测/复制玩家位置）”**。
3. 启动、读普通存档、进入可操作关卡后站住；等自动触发或按 F8 一次。
4. 观察 5–10 秒，看八云旁边是否出现新 NPC。
5. 发回 `<游戏目录>\Ng4Coop\ng4-spawn-n1d.log`，有图请截图。

## 关键日志判读

```text
n1.spawned call=... entity=0x... vtable_rva=0x...
n1.spawned.transform ... aux=... dst_state=... dst_ok=1
    player_state=... player_ok=1 spawner_state=... spawner_ok=...
n1.npc.before ... who=npc pos_bits=... rot_bits=...
n1.npc.before ... who=player pos_bits=...
n1.npc.before ... who=spawner pos_bits=...
n1.position.copied ... source=player ...
n1.npc.after ... who=npc pos_bits=...
```

- `dst_ok=0` / `n1.position.abort`：NPC Entity 的 `[entity+0x750]` 不是 B5 那个 aux 布局—
  下一步需从 vtable 找它的 Transform component；log 里有 `vtable_rva`。
- `dst_ok=1` 且 before pos 全0 / 与 player 不同 → 证实默认位置假设；复制后 after 应等于 player。
- 如果 copy 后仍看不到，state10 还是被清：需看是死亡/其他 callback。
- 如果 `n1.position.copied` 正常、player/after bits 相等且还是无模型：下一步才需查可见性（渲染）。
