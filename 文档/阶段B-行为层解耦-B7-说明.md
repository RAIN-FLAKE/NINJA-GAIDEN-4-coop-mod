# NG4 阶段 B · B7：清空新八云当前 Behavior，尝试只解除输入

版本 0.7.0（2026-12-25）。

## 为什么有 B7

B6 已成功：冻结新八云的 `Pl0000Impl::update` 后，它不再跟主角一起动（只是也会停掉动画/物理）。
B7 改成 `Pl0000Impl::update` 照常运行，只清掉新八云 `BehaviorComponent` 的当前 behavior：

```text
behavior = 0x84840(newEntityId)       // pt::engine::game::BehaviorComponent, vtable 0x2322da8
slot10   = vtable[10] = 0x15dc700
pre: current = [behavior+0x1c8]
call slot10(behavior)                 // 调 current->vtable[0x30]；写 +0x214=1；call 0x1283220；[+0x1c8]=0
after: [behavior+0x1c8] == 0
```

B7 不再安装 `pl0000_impl_update` 的冻结 Hook。`Pl0000Impl::update`（动画、物理、其它）
始终正常走；只对**新生成的那个 BehaviorComponent**调一次槽10。

## 制品

- `dist/Ng4SpawnB7-0.7.0.zip`：339,229 字节
  - SHA-256 `B57FC71079A7105C2F50F196EAB63AF07B371857518C9A15B21D3F5A819B0BFA`
- `build/spawn-b7/WINMM.dll`：911,872 字节
  - SHA-256 `B0D4A93D1E6491B7F8D50421412CFB9B1BFC2C3A68930B0FCE268C44393612AA`
- 清单 id `ng4-spawn-b7`，version 0.7.0。
- 新日志：`<游戏目录>\Ng4Coop\ng4-spawn-b7.log`

## 操作（一次）

1. 关闭游戏；**使用备份或可丢弃存档**。B7 仍主动生成并清空一个新 behavior，可能崩溃。
2. 管理器关闭 B6，启用 **“NG4 阶段B · 行为层解耦 B7（清空新八云当前 behavior）”**，应用。
3. 正常启动，读普通存档，进入**可操作关卡**后站住。
4. 等自动触发；没自动就在关卡内按 **F8 一次**（不要在标题画面按）。
5. 第二个八云出现后，移动/跳跃/攻击原主角，观察它是否仍一起动、是否还看得见、是否还在做待机/呼吸动画。
6. 发回 `Ng4Coop\ng4-spawn-b7.log`，有画面请截图。

## 日志

```text
aob.summary ... gate=PASS
spawn.aob.ready rules=5 all_unique=1
hook.ready count=4 read_hooks=1 spawn_b7_enabled=1 ...
spawn.baseline/arm/trigger/begin ...
spawn.return new_entity=... → spawn.entity_id resolved_matches=1 → spawn.pl0000 ... vtable_ok=1
spawn.transform.done copied_position=1 copied_rotation=1
b7.pre call=... behavior=0x... behavior_vtable_rva=0x2322da8 vt_ok=1
       slot10_fn_rva=0x15dc700 fn_ok=1 current_behavior=0x... current_vtable_rva=0x...
b7.after call=... behavior=... current_behavior=0x0 flag_214=0x... cleared=1
b7.done call=... end_behavior_called=1 update_freeze=0
spawn.done ... returned=1
```

### 判读

- **成功**：`b7.after cleared=1` 后，原主角可操作、第二个八云不再同步跟随且仍可见（动画是否继续另外记）。
- `b7.abort reason=precondition`：没有调用槽10，看 `current_behavior` 是否为 0 或 vtable/fn 不符。
- 清空后仍同步：current behavior 不是 PlayerControl，或输入走另一层。
- 原主角冻结/崩溃：槽10的作用比预期大。
- 新八云消失/僵住：animation/展示也在该 Behavior 层，下一步需更细的目标。

## 验证

`RESULT PASS main=14 aux=3`、5 条 spawn exact AOB `.org` 唯一、`-Wall -Wextra` 无告警、
LoadProbe exit0。尚未实机。
