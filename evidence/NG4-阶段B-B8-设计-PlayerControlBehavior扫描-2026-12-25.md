# NG4 阶段 B · B8 设计：只读扫描真正的 PlayerControlBehavior 实例

## 起点（B7 负结果）

B7 的 `b7.pre current_behavior` 等于 `spawn.pl0000` 且 vtable=0x216e688，
说明 `BehaviorComponent+0x1c8` 是关联的 Pl0000 wrapper，不是当前 behavior。
清空它（槽10）后 clone 消失。B7 废弃。真正的 `app::PlayerControlBehavior`
类型 getter 0xCEB2D0 位于 **vtable 0x220DE98 slot0**（21槽，类对象大小0x28）。

B8 = B5（生成+正确 Transform，保持原样同步） + 生成后的只读指针扫描。

## 扫描内容

目标：找**第一 qword == g_module_base + 0x220DE98** 的对象，即真正
`app::PlayerControlBehavior` 实例。

对每个已知对象根，以 8 字节步长扫描有限字节，每个字段值用 SafeRead 验证其首 qword：

| root | base | want |
|---|---|---:|
| `new_entity` | `spawn.return new_entity` | 0x870 |
| `new_pl0000` | `spawn.pl0000`（Pl0000 wrapper） | 0x760 |
| `new_impl` | `[new_pl0000+0x28]` | 0xC000 |
| `new_behavior` | `0x84840(newEntityId)` → pt::engine::game::BehaviorComponent | 0x400 |
| `new_aux` | `[new_entity+0x750]`（0x1284070 返回） | 0x1000 |
| `current_entity` | PM 原主角 Entity | 0x870 |
| `current_pl0000` | PM 原主角 Pl0000 wrapper | 0x760 |
| `current_impl` | `[current_pl0000+0x28]` | 0xC000 |
| `current_behavior` | 0x84840(PM+0x2238) | 0x400 |
| `current_aux` | `[current_entity+0x750]` | 0x1000 |

日志：

```text
b8.config call=... target_vtable_rva=0x220de98 new_entity=... new_pl0000=...
          new_impl=... new_behavior=... new_aux=... new_behavior_vtable_rva=0x2322da8 ...
b8.root.behavior_component expected_vtable_rva=0x2322da8 new_rva=... current_rva=...
b8.scan root=... base=... want=... checked=... hits=...
b8.hit root=<root> off=0x... ptr=0x... vtable_rva=0x220de98
b8.done total_hits=...
```

没有清空/冻结、没有调用新对象方法，只读内存；原有 B5 生成、Transform 复制、日志照常。
没有新增 Hook；`hook.ready count=4 ... spawn_b8_enabled=1`。

## 制品

- `dist/Ng4SpawnB8-0.8.0.zip`：339,407 字节
  - SHA-256 `B303C3BA4DC7F39D1FF2293F9B54CED44E6E286C82C9241B6A46A9595393BE1C`
- `build/spawn-b8/WINMM.dll`：912,896 字节
  - SHA-256 `13BDAD3C2F01B4332C0FC70AEFCC2CE459064AB0D65C53291F8BC68A26A2605D`
- 构建 `RESULT PASS main=14 aux=3`，5条 spawn AOB 唯一，`-Wall -Wextra` 无告警，
  LoadProbe exit0。尚未实机。

## 判读

- 若新根（`new_impl/new_behavior/new_pl0000/new_aux/new_entity` 或它们的直接指针）出现
  `b8.hit ... ptr=<PlayerControlBehavior>` → 找到 clone 实例及字段偏移。
  下一步可对它单独禁能（例如 slot4 状态字节/其外部开关），继续不动整个 update。
- 若只有 current 根命中，clone 没有独立实例→可能共享/没有 PlayerControlBehavior；
  说明输入来自别处。
- 若 `total_hits=0`：这 10 个根（直接字段）不含 vtable 0x220DE98 的实例；
  下一轮扩展到更宽的堆扫描或追 `Pl0000Impl::update` 的独立虚拟调用。

本轮为读扫描，不会影响游戏状态；用户应看到和 B5 相同的可见同步第二八云。
