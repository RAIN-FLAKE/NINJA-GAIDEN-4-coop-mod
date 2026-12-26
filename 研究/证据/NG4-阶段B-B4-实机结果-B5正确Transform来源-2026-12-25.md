# NG4 阶段 B · B4 实机结果：Transform 对象取错，B5 用 entity+0x750 修正

## 1. B4 确实运行了生成，但 Transform 复制没执行

`J:\SteamLibrary\steamapps\common\NINJAGAIDEN4\Ng4Coop\ng4-spawn-b4.log`（122389 字节、487 行）
主进程 pid 10148，14:01:15.311 启动。

```text
aob.summary ... required_unique=6/6 all_unique=1 gate=PASS
spawn.aob.ready rules=5 all_unique=1
hook.ready count=4 read_hooks=1 spawn_b4_enabled=1
spawn.baseline call=237 token=0x01012ba1 ctx=0x3bcfc21ba00 ...
spawn.arm reason=token_and_ctx_changed call=1985 token=0x010125a0 ctx=0x3bd58110680
spawn.trigger ... call=2160
spawn.return new_entity=0x3bd54868200 same_as_current=0
spawn.entity vtable_rva=0x22e1e40 vtable_ok=1 id_token=0x01010ef2
spawn.entity_id resolved_matches=1
spawn.pl0000 behavior=0x3bd542dae00 pl0000=0x3bd5443d800 vtable_rva=0x216e688 vtable_ok=1

spawn.transform.read call=2160 current_behavior=0x3bd4a0eb180
    new_behavior=0x3bd542dae00 src_state=0x0 dst_state=0x0 src_ok=0 dst_ok=0
spawn.transform.abort call=2160 reason=state_null
spawn.done call=2160 returned=1
```

即 B4 的 5 条 AOB 都过，关卡内 builder 成功创建了完整 Entity；但它在复制 Transform 前发现
`state=0` 而中止复制（**没有调用任何 setter**），随后照常 `spawn.done`。用户体感与 B2 相同
（周期性失控/黑屏/地形杀、看不到新模型）与“位置未修”一致。

## 2. 错在哪：0x84840 的 Behavior ≠ 0x1284070(entity) 的 Transform 持有对象

之前我依据 `0x51f070` 的 `0x12ec860(EntityId)` 结果 +0x110 来推断 `g_get_behavior=0x84840`
返回对象有 Transform。**这两条取组件链并不相同**：

```text
0x12ec860(EntityId):
    Entity* e = 0x1272880(EntityId);
    return 0x1284070(e)

0x1284070(rcx=e):
    add rcx,0x10
    jmp 0x1b80ca0

0x1b80ca0:  mov rax,[rcx+0x740]; ret     // == [e+0x750]
```

而 `0x84840` 返回的是另一份 BehaviorComponent 指针（vtable 0x2322da8），其 `+0x118` 链为 0，
没有这个 Transform。B4 的 read 行证明：两个 `g_get_behavior` 指针都不是那个 Transform 对象。

更直接的静态依据来自 `0x62b9f0` 原版创建主角后的代码：

```text
0x62ba53 call 0x12da2b0 → r15 = NewEntity
0x62ba5e call 0x1284070(r15) → rax
0x62ba66 test rax,rax; je ...
0x62ba6b lea rbx,[rax+0x110]
0x62ba7c call 0x1273990(rbx, r14+0x14f0)   // 写位置
0x62ba8b call 0x1273950(rbx, r14+0x1500)   // 从 Euler 写旋转
0x62ba90..0x62baa8: 清空 PM+0x14f0..+0x1508
```

这就是原主角创建后获得的“放置到出生点”的后续；我们的重复调用只做了 builder，没做这段。
`0x1273950` 经 0x1b57c80 把 12 字节 Euler 转四元数写 state+0x90；`0x1273930` 直接复制
state+0x90 的四元数（HelpNpcSpawner 路径用它）。B5 继续使用已 AOB 命中的 0x1273930。

## 3. B5：用正确对象

B5 在 builder 返回后，直接读每个 Entity 的 `+0x750`：

```text
current_aux = *(uint64_t*)(current_entity + 0x750)
new_aux     = *(uint64_t*)(new_entity + 0x750)
src_state   = *(uint64_t*)(*(uint64_t*)(current_aux + 0x118) + 0x28)
dst_state   = *(uint64_t*)(*(uint64_t*)(new_aux + 0x118) + 0x28)

0x1273990(new_aux+0x110, src_state+0x80)   // position
0x1273930(new_aux+0x110, src_state+0x90)   // quaternion
```

日志字段改为 `current_aux/new_aux/src_state/dst_state`，并保留 before/after 的原始 pos/rot words。
无新增 AOB（仍是原来已验证的 5 条 spawn rules）；没有0x1272a10扫描。

## 4. B5 制品

- `dist/Ng4SpawnB5-0.5.0.zip`：338,432 字节
  - SHA-256 `493D0E0789E563A276F4BC891B3672E276B73C1795AE0E27981264C9EFF44CA8`
- `build/spawn-b5/WINMM.dll`：909,312 字节
  - SHA-256 `6BCBA5FAAFC491D368FE7531120EDD04D7ACC0DC2C00E211A5E9100C037E85C3`
- 日志：`Ng4Coop\ng4-spawn-b5.log`

构建：`RESULT PASS main=14 aux=3`；5条 spawn exact AOB 在 .org 唯一；`-Wall -Wextra` 无告警；
宿主机 LoadProbe exit0。

### 下一次日志

`spawn.aob.ready rules=5 all_unique=1` → `spawn.arm` → `spawn.begin` →
`spawn.transform.read ... current_aux=0x... new_aux=0x... src_state=0x... dst_state=0x...
src_ok=1 dst_ok=1` → `spawn.transform.before/after` → `done copied_position=1 copied_rotation=1`。
若 B5 状态读取仍失败，才考虑 aux+0x118 链的具体偏移需进一步验证；但本次已按 0x62b9f0 原版
放置对象对齐。
