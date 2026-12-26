# NG4 阶段 B · B3：关卡内生成 + 复制主角 Transform

> **实机状态更新：B3 0.3.0 在门控阶段因 `spawn_transform_state` AOB 运行时未命中而
> `spawn.abort ... hooks_installed=0 attempted=0`，没有运行生成或 Transform 复制。
> 请改用 B4（见 `阶段B-关卡内生成B4-手动Transform链-说明.md`）。**

版本 0.3.0（2026-12-25），构建 22187166。

## 为什么有 B3

B2 实机日志确认：进入关卡后（token 从 `01012ba1` → `010125a0`）自动调用
`0x12da2b0(ctx, template)` **成功**返回新 Entity、EntityId 可解析、Pl0000 vtable_ok=1，
而且 PM 仍指向原主角。但你实际看到的是每隔一段时间失控、黑屏、扣血到丝血，看不到新模型。
B1 已在主菜单证明此创建路线能生成可见可操控的第二个八云。

因此最可能的问题是：**新 Entity 没有原主角在关卡加载后得到的“放到合法出生点”后续处理**，
处于默认/无效位置反复触发类似地形杀的反馈。B3 在生成后立即把当前主角的位置和旋转复制给新 Entity，
并在日志里记录 before/after 原始值，既可尝试修复也可验证这个假设。

## B3 相对 B2 的改动

沿用 B2 的触发（首次主菜单只记 baseline；token/ctx 变化自动等待 120 次 PM 回调；关卡内 F8
兜底；每进程一次）。新增：

- 生成返回后，`behavior = get_behavior(newEntityId)`，`pl0000 = cast(behavior)` 原样记录；
- 取当前主角 context：`current_behavior = get_behavior(PM+0x2238)`；
- 用 `0x1272a10(behavior+0x110)` 取两端 Transform state；
- 调用 **游戏自身** 的 `0x1273990(new_behavior+0x110, currentState+0x80)` 和
  `0x1273930(new_behavior+0x110, currentState+0x90)` 复制位置与旋转；
- 日志：`spawn.transform.before/after` 各输出两组 4 个 32-bit word；
  `spawn.transform.done copied_position=1 copied_rotation=1`。

**新改动仍然只写新 Entity 的变换，不改原主角，不写 PM+0x2238。**
仍有可能崩溃或有异常，请用备份/可丢弃存档。

## 制品

- `dist/Ng4SpawnB3-0.3.0.zip`：338,333 字节
  - SHA-256 `0DB7C71C47E660D8419E04E1E797DE24738B54C72709C0EC286B636956FCFCB8`
- `build/spawn-b3/WINMM.dll`：908,800 字节
  - SHA-256 `A9FC0E2FC68CBBD9C00863C46D07D586C921B3DBF26F03C42946BC432084BE25`
- 清单 id `ng4-spawn-b3`，version 0.3.0，kind `ng4-steam-coop`。
- 日志文件：`<游戏目录>\Ng4Coop\ng4-spawn-b3.log`（独立新文件）。

## 操作（只需一次）

1. 关闭游戏；**使用备份或可丢弃存档**。
2. 管理器中关闭 B2，启用 **“NG4 阶段B · 关卡内生成 B3（复制主角 Transform）”**，应用。
3. 正常启动、读取普通存档，真正进入**可操作关卡**后站住。
4. 等自动触发（token/ctx 变化后约 120 次回调，数秒）。若没有自动，**在关卡内按一次 F8**。
5. 观察：是否出现第二个八云、是否有此前黑屏/失控制/扣血。
6. 发回 `ng4-spawn-b3.log`；有画面请附图。

不要在主菜单按 F8。看到 `spawn.begin` 或已经出现第二个角色后不要再按 F8。

## 日志判读

在 B2 的 `spawn.baseline / spawn.arm / spawn.trigger / spawn.return / spawn.entity /
spawn.entity_id / spawn.pl0000` 之后还会出现：

```text
spawn.transform.config set_position_rva=0x1273990 set_rotation_rva=0x1273930 transform_state_rva=0x1272a10
spawn.transform.read call=... current_behavior=... new_behavior=... src_state=... dst_state=... src_ok=1 dst_ok=1
spawn.transform.before call=... who=current state=... pos_bits=... rot_bits=...
spawn.transform.before call=... who=new state=... pos_bits=... rot_bits=...
spawn.transform.after call=... who=new state=... pos_bits=... rot_bits=...
spawn.transform.done call=... copied_position=1 copied_rotation=1
spawn.done call=... returned=1
```

关键判断：

- 若 `before` 的 current/new pos_bits 不同，而 `after new` 等于 `before current`，说明位置假设被证实且复制成功；
- 若 `src_ok=0`/`dst_ok=0`/`spawn.transform.abort`，则说明 Behavior+0x110 的 Transform 假设不成立，
  这是下一轮要看的点；
- 若变换复制成功且这次出现第二个八云并消除异常，则问题闭环；
- 若复制成功但仍异常，说明问题不是位置而是新 Entity 的玩家归属/组件状态，需要继续静态追。

## 构建验证

- 原 14 主 + 3 辅 AOB selftest `RESULT PASS main=14 aux=3`；
- 6 条 spawn exact AOB（builder/context/template + 3 个 transform helper）在 `.org .text` 唯一；
- `-Wall -Wextra` 无告警；宿主机 LoadProbe exit 0，独立 B3 日志正常创建。

尚未实机验证 B3。
