# NG4 阶段 A · A1.4 Entity 分配器实机结果（2026-12-25）

原始日志：`J:\SteamLibrary\steamapps\common\NINJAGAIDEN4\Ng4Coop\ng4-diag-a1.log`
（A1.4 后 313968 字节、1330 行；主会话 pid 25104，13:05:26.254 起，13:07:01 结束）。
无 hook.abort / hook.install_failed / exception.unhandled。

## 1. 门控与 Hook

```text
aob.summary main_unique=14/14 aux_unique=3/3 required_unique=6/6 all_unique=1 gate=PASS
hook.install name=player_manager_update ... status=OK
hook.install name=entity_slot_register ... status=OK
hook.install name=pl0000_factory ... status=OK
hook.install name=entity_allocator rva=0x12da350 target=0x7ff64014a350 stolen_bytes=16 ... status=OK
hook.ready count=4 observe_only=1 object_writes=0
```

`entity.register` 仍只 1 次（MainGameInstance，vtable_rva `0x2326128`）。
`pl0000.factory` 两次：13:05:47.392 → `Pl0000=0x274022f0000`；13:06:16.132 →
`Pl0000=0x273fc301800`；两次 vtable_ok=1。

## 2. `0x12da350` 确实在大量分配 0x870、vtable 0x22e1e40 的 Entity

`diag.summary` 13:06:56：`alloc_calls=7476 alloc_logged=149 alloc_vtable_ok=1`（最终会更大）。
`alloc.callers` 最终：`0x12da203:178, 0x12d4949:7219, 0x12da502:79`，共三种 caller 返回地址，
都在静态已知的 0x12da350 三个 callers 上：

| caller 返回 RVA | 所属调用函数 | 实际计数 |
|---:|---|---:|
| `0x12da203` | `0x12da1c0` | 178 |
| `0x12d4949` | `0x12d4920` | 7219 |
| `0x12da502` | `0x12da490` | 79 |

149 条抽样的 `entity.alloc ... vtable_rva=0x22e1e40 vtable_ok=1` 全部一致，
证明 `0x12da350` 就是该 vtable 类型的 Entity 分配器，而且在普通存档运行中持续被调用。
同时说明“只有一个场景 Entity 登记入口”的想法不对：这里每个正常场景 Entity 走的是
`0x12da350` 构造，不走 MainGameInstance 的 `0x1B54BF0`。

### 2.1 三个 caller 的典型 backtrace

- `0x12da203`（0x12da1c0）：例如
  `0x12da203>0x13cee1c>0x13cd86f>0x12b494f>0x1267010...`
  或 `0x12da203>0x1886165>0x188b325>0x1b7b958>...`。
- `0x12d4949`（0x12d4920，主产量 7219）：多数
  `0x12d4949>0x1e8e71c>0x1da9059>0x1da8dd4>0x1da8a55>0x1bdb067>0x2047c5d>0x102c66b...`；
  另见带额外 `0x1daa076` 帧的变体（栈上展开/递归层）。
- `0x12da502`（0x12da490）：共有三种不同上层：
  - A: `0x12da502>0x12da2ed>0x62835b>0x62d33f>0x626410>0x4ed7aa>...>`（SceneObjectState=5 刷新链）
  - B: `0x12da502>0x12da2ed>0x5338fe>0x6032b9>0x570872>0x916e3>0x6176d7>...`（A1.3 中也见过的路径）
  - C: `0x12da502>0x12da2ed>0x604990>0x6032b1>0x570872>...`
  说明 0x12da490 是一类可多次复用的创建包装，不只玩家创建调用。

## 3. `alloc_match=0` 不是失败，而是 A1.4 的比较字段设计不足

`pm.state` 两次 changed=1：

- 13:05:47.455 call=3779：store `0x273bec8ed00`, token `0x01012ba1` (index 76705),
  entity **`0x274022a1c00`**, entity_vtable_rva `0x22e1e40`, behavior `0x27402270880`,
  behavior_vtable_rva `0x2322da8`, Pl0000 `0x274022f0000`, vtable_ok=1。
  63ms 前工厂 1 返回 Pl0000。
- 13:06:16.143 call=4912：store `0x273bec8ed00`, token `0x010125a0` (index 75168),
  entity **`0x274c81a0600`**, entity_vtable_rva `0x22e1e40`, behavior `0x274c8121a80`,
  behavior_vtable_rva `0x2322da8`, Pl0000 `0x273fc301800`, vtable_ok=1。
  11ms 前工厂 2 返回 Pl0000。

两次 `pm.state ... alloc_match=0`。A1.4 的 `alloc_match` 只比较
`entity == g_last_alloc_entity`（最近一次分配的返回值）。两次状态检查时，上一次分配
已经被后续大量分配覆盖（约 90 秒内 7476 次分配；其中 7219 次来自 0x12d4920），
故这个字段不能否定关联。且 A1.4 的抽样日志（149/7476）中没有直接出现这两个 entity 地址
（抽样只含前32次、caller首见、每64次），所以**尚未用日志直接匹配成功**。

结论：分配器与 vtable 一致、时间吻合、静态链一致，证据很强，但还差“同一指针”的最后验证。
下一步 A1.5 用 65536 条分配历史做精确反查：
`pm.state changed=1` 时查询该 Entity 指针在 `0x12da350` 返回历史中的 seq/caller/参数。

详细 log 重点：

```text
entity.alloc tid=23752 call=1 caller_rva=0x12da203 ... entity=0x274040a0800 vtable_rva=0x22e1e40 vtable_ok=1
entity.alloc tid=31620 call=2 caller_rva=0x12d4949 ... entity=0x274c6020200 vtable_rva=0x22e1e40 vtable_ok=1
entity.alloc tid=21920 call=93 caller_rva=0x12da502 ... entity=0x273fa1f0200 vtable_rva=0x22e1e40 vtable_ok=1
```

（未做：生成、对象写入、Hook 之外任何副作用。）
