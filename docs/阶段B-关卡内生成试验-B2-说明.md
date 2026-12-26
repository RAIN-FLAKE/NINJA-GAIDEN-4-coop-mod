# NG4 阶段 B · 关卡内生成试验 B2

日期：2026-12-25；版本 0.2.0；适用构建 22187166。

## 先说结论

B1 已经在主菜单/标题画面成功生成一个**可见、可输入、可移动、可切换装备、可跳跃的玩家八云**：
新 Entity `vtable_rva=0x22e1e40`，新 EntityId `0x01012b7e` 可解析回自身，Pl0000
`vtable_rva=0x216e688`，`pl0000.factory` 第2次调用也出现。T1 的创建路线成立。

B1 只在最初的有效 PlayerManager 状态（主菜单）生成一次，所以进入关卡时不会再次生成；
场景切换会卸掉菜单里的对象。B2 已把触发改到关卡内，并加 F8 手动兜底。

## B2 改动

- 第一个有效状态（主菜单）**只记录基线，不生成**：
  `spawn.baseline token=... ctx=... wait_for_level_change=1`。
- 进入关卡后，若 `pm.token` 或 `0xf17ea0(PM)` 的 ctx 相对基线变化，记 `spawn.arm`，
  再等 120 次 PlayerManager 回调后调用一次：
  `0x12da2b0(0xf17ea0(PM), 0x12bf3c0(PM+0x38))`。
- 兜底：**在可操作关卡中按一次 F8**。worker 每 250ms 轮询，看到按下会写
  `spawn.hotkey key=F8 pressed=1`，随后（下一个详细 PM 点）记
  `spawn.trigger reason=f8_hotkey` 并执行同一次调用。
- 仍只尝试一次；不写 `PM+0x2238`，不循环重试；调用前逐行 flush。
- 如果刚进关卡时自动判定没触发，**按 F8**。**不要在标题画面按 F8**（那会像 B1 一样
  在菜单生成并消耗掉唯一的一次机会）。

其他四个只读 Hook、分配环、AOB 门控保持不变。日志是独立文件：
`<游戏目录>\Ng4Coop\ng4-spawn-b2.log`。

## 制品

- `dist/Ng4SpawnB2-0.2.0.zip`：337,316 字节
  - SHA-256 `25D5545D610CE9F7B2981C153233A23B2D8A01311A0E0F05BBA0E182B2DDD692`
- `build/spawn-b2/WINMM.dll`：905,728 字节
  - SHA-256 `C7ECEA502E835E914E5844D0A926CEA8485BC6563240E964763793236CB7AB12`
- 清单 id `ng4-spawn-b2`，version 0.2.0，kind `ng4-steam-coop`。

## 操作（只用一次）

1. 关闭游戏。**备份或使用可丢弃存档**。B2 仍会主动创建对象，可能崩溃。
2. 管理器关闭 B1，启用 **“NG4 阶段B · 关卡内生成 B2（F8 / 场景切换触发）”**，应用。
3. 正常启动、读普通存档，真正进入**可操作关卡**（有 HUD/能控制主角）后站住。
4. 等几秒看是否自动出现 `spawn.arm` → `spawn.begin`；若没有自动生成，**在关卡里按一次 F8**。
5. 看是否出现第二个角色型实体。

## 日志判读

```text
aob.summary ... required_unique=6/6 all_unique=1 gate=PASS
spawn.aob.ready rules=3 all_unique=1
hook.ready count=4 read_hooks=1 spawn_b2_enabled=1 ...

spawn.baseline call=... token=0x01012ba1 ctx=0x... wait_for_level_change=1
spawn.arm reason=token_changed|ctx_changed|token_and_ctx_changed call=...
    或
spawn.hotkey key=F8 pressed=1
spawn.trigger reason=f8_hotkey call=...

spawn.begin ... pm=... current_entity=...
spawn.precondition ... ctx_ok=1 template_ok=1
spawn.about_to_call ... builder_rva=0x12da2b0 ...
spawn.return new_entity=0x... same_as_current=0
spawn.entity vtable_rva=0x22e1e40 vtable_ok=1
spawn.entity_id resolved_matches=1
spawn.pl0000 vtable_rva=0x216e688 vtable_ok=1
spawn.done returned=1
```

如果按 F8 后没有 `spawn.hotkey`：按键没被 worker 看到，可在关卡里再按一次 F8（它还没有尝试，
不会重复生成）。一旦看到 `spawn.begin` 就**不要**再按 F8。按 `spawn.done` 后无论结果如何都
不要重复按。

如果自动和 F8 都触发，`g_b1_attempted` 只能保证第一次；**一旦 `spawn.begin` 出现就停手**。

## 已验证 / 未验证

已验证：B1 实机两次成功；B2 `RESULT PASS main=14 aux=3`，三条 spawn exact AOB 唯一，
编译 `-Wall -Wextra` 无告警，宿主机 LoadProbe exit 0 并写独立 B2 日志。
未验证：B2 的关卡内触发与生成；关卡内的 ctx/template 是否仍是玩家模板；
自动检测是否依赖 token/ctx 变化，若没有变化需用 F8。
