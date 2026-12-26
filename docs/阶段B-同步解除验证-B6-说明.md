# NG4 阶段 B · B6：冻结新八云的 Pl0000Impl::update 验证同步来源

版本 0.6.0（2026-12-25）。

## 目标

B5 已成功：关卡内第二个八云同屏、可见，而且**输入与主角完全同步**。B6 只增加一处验证：
让新八云的 `Pl0000Impl::update` 停止调用，观察它是否留在原地、而原主角仍然正常响应操作。
这能判断“输入同步”是否就挂在该角色的每帧 update 上。

## 机制（静态已核对）

- wrapper 0x216e688 的 `0x917b0`：`mov rcx,[rcx+0x28]; mov rax,[rcx]; jmp [rax+0x30]`
  → `0x571e50` = `Pl0000Impl` vtable 第6项 = `Pl0000Impl::update`。
- B6 新增第 5 个 Hook，挂在 `0x571e50`（steal 14 字节，vtable 原 AOB `pl0000_impl_update`）。
- 生成 + Transform 复制成功后，读新 wrapper 的 `+0x28` 得新 Impl；确认其 vtable
  `0x2156d80`，并确认不是当前主角的 Impl。
- 先放行 **60 次该 Impl 的 update** 让其初始化；之后每次该 Impl 的 update 直接 return，
  **不再调用 trampoline**。原主角的 Impl 不相同，绝不会被跳过。
- B6 不改 clone 的字段，不改原主角；唯一区别是跳过新 clone 的 update。

## 制品

- `dist/Ng4SpawnB6-0.6.0.zip`：339,129 字节
  - SHA-256 `BB85EE582DA7A3665AF2FC8D0C7CE1B515C711523FD574C2883D4F9437AA6C99`
- `build/spawn-b6/WINMM.dll`：911,360 字节
  - SHA-256 `35D3E0DE7353574C73304C529090898699B280FE7C21A7087B93DBA8707D0B5D`
- 清单 id `ng4-spawn-b6`，version 0.6.0。
- 新日志：`<游戏目录>\Ng4Coop\ng4-spawn-b6.log`

## 操作（一次）

1. 关闭游戏。**务必使用备份或可丢弃存档**。B6 会生成并开始跳过新 clone 的 update，可能崩溃。
2. 管理器关闭 B5，启用 **“NG4 阶段B · 同步解除 B6（冻结新八云 update）”**，应用。
3. 正常启动，读普通存档，真正进入**可操作关卡**后站住。
4. 等自动触发（token/ctx 变化后等 120 次 PM 回调）；如果没自动，在关卡内按 **F8 一次**。
5. 看到第二个八云出现后，**先原地等约 2–3 秒**（让它放行完 60 次 update）。
6. 再移动主角、攻击/跳。观察第二个八云是否留在原地、原主角是否还能操作。
7. 发回 `Ng4Coop\ng4-spawn-b6.log`；有画面请附图。

不要在主菜单按 F8；一旦出现 `spawn.begin` 就不要重复按。

## 日志要点

```text
aob.summary ... required_unique=6/6 all_unique=1 gate=PASS
spawn.aob.ready rules=5 all_unique=1
hook.install name=pl0000_impl_update rva=0x571e50 ... stolen_bytes=14 ... status=OK
hook.ready count=5 read_hooks=1 spawn_b6_enabled=1 ...
b6.config enabled=1 target=pl0000_impl_update rva=0x571e50 ... warmup_updates=60 ...

spawn.begin ... → spawn.entity_id resolved_matches=1 → spawn.pl0000 ... vtable_ok=1
spawn.transform.done copied_position=1 copied_rotation=1
b6.arm call=... wrapper=... impl=... impl_vtable_rva=0x2156d80 impl_ok=1
       current_impl=... distinct=1 freeze_at_updates=... warmup=60
b6.seen call=... impl=... freeze_at=... warmup=60
b6.freeze.skip call=... impl=... skipped_since=1
diag.summary ... b6_impl_calls=... b6_target_impl=... b6_freeze_at=... b6_skipped=...
```

### 如何认定结果

- **成功**：出现 `b6.freeze.skip`，之后 `b6_skipped` 在 summary 中递增；**原主角仍能动，第二个八云停住且仍可见。** 说明克隆同步输入挂在它的 update 上，可通过停用它来做独立控制/AI。
- **两个都还同步**：说明该 update 不是其移动/输入的唯一来源，需继续找。
- **原主角也被冻结**：看 `b6.arm` 的 `current_impl` 与 `new_impl distinct` 和 vtable；说明 target 错了。
- **克隆消失/不可见**：说明 update 还负责可见性/渲染状态；下一版只遮断其输入子路径。
- **崩溃**：反馈最后一条日志；这同样是有效失败层。

## 验证

`RESULT PASS main=14 aux=3`、5 条 spawn exact AOB `.org` 唯一、`-Wall -Wextra` 无告警、
LoadProbe exit0。尚未实机。
