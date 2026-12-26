# NG4 阶段 B · B5：用 entity+0x750 的 Transform 持有对象

版本 0.5.0（2026-12-25），构建 22187166。

## B4 看到了什么

B4 运行成功：`gate=PASS`、`spawn.aob.ready rules=5 all_unique=1`、关卡内
`spawn.return new_entity=0x3bd54868200`、新 Entity vtable `0x22e1e40`、
EntityId `0x01010ef2 resolved_matches=1`、Pl0000 `0x3bd5443d800` vtable `0x216e688 vtable_ok=1`。

但它随后：

```text
spawn.transform.read current_behavior=0x3bd4a0eb180 new_behavior=0x3bd542dae00
    src_state=0x0 dst_state=0x0 src_ok=0 dst_ok=0
spawn.transform.abort reason=state_null
```

即 **没有执行 Transform setter**，所以体感与 B2 相同。原因是我把 `0x84840` 返回的
BehaviorComponent 错当成 `0x12ec860` 返回的带 Transform 的对象。原版 `0x62b9f0` 在创建主角后
实际调用的是 `0x1284070(entity)`，返回 `[entity+0x750]`；再对 `对象+0x110` 用
`0x1273990` / `0x1273950` 写入出生位置/旋转。B5 改用这个正确对象。

## B5 改动

- 生成成功后读取：
  ```text
  current_aux = *(uint64_t*)(current_entity+0x750)
  new_aux     = *(uint64_t*)(new_entity+0x750)
  ```
  （就是 0x1284070 的静态等价：[entity+0x10+0x740] = [entity+0x750]。）
- 再按 **aux** 对象读取 state：
  `[aux+0x118] -> holder; [holder+0x28] -> state`，并记录 src/dst state。
- 用已通过运行时 AOB 的 `0x1273990`（position）和 `0x1273930`（quaternion）写新 aux：
  `new_aux+0x110`，源为 `src_state+0x80` 与 `src_state+0x90`。
- 没有任何新的 AOB 或扫描小函数；仍是原来的 5 条 spawn rules。
- 触发与 B4 完全一样：主菜单只记 baseline；进入关卡 token/ctx 变化自动等待120次回调；
  关卡内 F8 兜底；每进程只尝试一次；不写 PM+0x2238。

## 制品

- `dist/Ng4SpawnB5-0.5.0.zip`：338,432 字节
  - SHA-256 `493D0E0789E563A276F4BC891B3672E276B73C1795AE0E27981264C9EFF44CA8`
- `build/spawn-b5/WINMM.dll`：909,312 字节
  - SHA-256 `6BCBA5FAAFC491D368FE7531120EDD04D7ACC0DC2C00E211A5E9100C037E85C3`
- 清单 id `ng4-spawn-b5`，version 0.5.0。
- 新日志：`<游戏目录>\Ng4Coop\ng4-spawn-b5.log`。

## 操作（只需一次）

1. 关闭游戏；用备份或可丢弃存档（B5 会创建 Entity 并改写新实体 Transform）。
2. 管理器关闭 B4，启用 **“NG4 阶段B · 关卡内生成 B5（正确 Transform 来源）”**，应用。
3. 正常启动，读普通存档，真正进入**可操作关卡**后站住。
4. 等自动触发；没自动就在关卡内按 **F8 一次**（不要在标题画面按）。
5. 看是否出现第二个八云、是否还有 B2 的地形杀式异常。
6. 发回 `Ng4Coop\ng4-spawn-b5.log`；成功画面可截图。

## 判读

```text
aob.summary ... required_unique=6/6 all_unique=1 gate=PASS
spawn.aob.ready rules=5 all_unique=1
hook.ready count=4 read_hooks=1 spawn_b5_enabled=1 ...
spawn.baseline ...
spawn.arm reason=token_and_ctx_changed ...
spawn.begin ...
spawn.return new_entity=0x... same_as_current=0
spawn.entity_id ... resolved_matches=1
spawn.pl0000 ... vtable_rva=0x216e688 vtable_ok=1
spawn.transform.read ... current_aux=0x... new_aux=0x... src_state=0x... dst_state=0x...
    src_ok=1 dst_ok=1
spawn.transform.before ... who=current ...
spawn.transform.before ... who=new ...
spawn.transform.after ... who=new ...
spawn.transform.done ... copied_position=1 copied_rotation=1
spawn.done ... returned=1
```

- `src_ok=1 dst_ok=1` 表示这次对象和 state 都取到了（B4 是 0）。
- `before current` 与 `before new` 位置通常应不同，`after new` 应等于 `before current`。
- 如果仍看不到第二个八云：在确认 `src/dst state` 有效且 `after` 已等于 current 后，下一层问题
  就不是位置，而是新 Entity 的可见性/玩家槽位/组件状态。

## 已做/未做

构建 `RESULT PASS main=14 aux=3`、5 条 spawn exact AOB `.org` 唯一、`-Wall -Wextra` 无告警、
宿主机 LoadProbe exit0。B4 实机数据见
`研究/证据/NG4-阶段B-B4-实机结果-B5正确Transform来源-2026-12-25.md`。B5 尚未实机。
