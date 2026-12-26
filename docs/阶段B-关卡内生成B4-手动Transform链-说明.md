# NG4 阶段 B · B4：修正 B3 的 Transform state 读取

> **实机状态更新：B4 0.4.0 已运行，builder 成功，但 Transform 读取用了错误的
> BehaviorComponent（0x84840）：`src_state=0 dst_state=0`，`spawn.transform.abort reason=state_null`。
> 没有执行 setter。请改用 B5（`阶段B-关卡内生成B5-正确Transform来源-说明.md`）。**

版本 0.4.0（2026-12-25），构建 22187166。

## 首先：B3 实际没有运行

B3 的日志在门控阶段已经安全中止：

```text
aob.rule kind=spawn idx=05 id=spawn_transform_state ... hits=0 ... status=MISS
spawn.abort reason=route_aob_not_unique hooks_installed=0 attempted=0
```

因此你上次看到的“没有黑屏/失控/扣血、也看不到第二个实体”是 B3 **没有安装 Hook、没有调用
builder** 的结果，不是 Transform 修复后的实验结论。B4 修正了这一点。

## B4 改了什么

- 不再把 `0x1272a10` 当作要扫描的小函数。它只是静态的取 state helper：
  `mov rax,[rcx+8]; mov rax,[rax+0x28]; ret`。
- B4 直接按这条指针链读：
  ```text
  holder = *(uint64_t*)((uint8_t*)behavior + 0x118)
  state  = *(uint64_t*)(holder + 0x28)
  ```
  都用 SafeRead/ReadableRange 防护；取到 state 再读 `+0x80` 的位置和 `+0x90` 的旋转。
- 仍然调用通过运行时 AOB 的 `0x1273990` / `0x1273930` 设置新 Entity 的 Transform。
- 其余照旧：B2 的关卡内触发（token/ctx 变化后等 120 次 PM 回调自动，关卡内 F8 兜底），
  生成成功返回后立刻复制当前主角 Transform；每进程只尝试一次。

现在 kSpawnRules 只剩 5 条，全部在运行时验证过：builder / context / template /
position setter / rotation setter。`spawn.transform.config` 日志会显示
`state_read=manual_ptr_chain expected_old_state_rva=0x1272a10`。

## 制品

- `dist/Ng4SpawnB4-0.4.0.zip`：338,346 字节
  - SHA-256 `63452681C68FB7C40BC544612DE0E214702AAFB61B6F543743A9F67DDEA4B3`
- `build/spawn-b4/WINMM.dll`：908,800 字节
  - SHA-256 `6D98EF41CE92E0AEF4E693E85685B02BFF5ABD80F185AA11ED73D0658C9EE1E6`
- 清单 id `ng4-spawn-b4`，version 0.4.0。
- 日志：`<游戏目录>\Ng4Coop\ng4-spawn-b4.log`（独立新文件）。

## 操作（只需一次）

1. 关闭游戏；**先用备份或可丢弃存档**。B4 会主动生成 Entity 并短暂改写新 Entity 的位置。
2. 管理器关闭 B3，启用 **“NG4 阶段B · 关卡内生成 B4（手动 Transform 链）”**，应用。
3. 正常启动、读普通存档，真正进入**可操作关卡**后站住。
4. 等自动触发；没自动就在关卡里按 **F8 一次**。不要在标题画面按。
5. 等待并观察：是否出现第二个八云；是否还有 B2 那种黑屏/失控/扣血。
6. 发回 `Ng4Coop\ng4-spawn-b4.log`；成功画面截图最好。

## 判读

门控：

```text
aob.summary ... required_unique=6/6 all_unique=1 gate=PASS
spawn.aob.ready rules=5 all_unique=1
hook.ready count=4 read_hooks=1 spawn_b4_enabled=1 ...
```

触发与调用：

```text
spawn.baseline ...
spawn.arm reason=token_and_ctx_changed ...
spawn.trigger ... token=0x010125a0 ...
spawn.begin ...
spawn.return new_entity=0x... ...
spawn.entity vtable_rva=0x22e1e40 vtable_ok=1
spawn.entity_id resolved_matches=1
spawn.pl0000 vtable_rva=0x216e688 vtable_ok=1
```

新增 Transform 证据：

```text
spawn.transform.read ... src_state=0x... dst_state=0x... src_ok=1 dst_ok=1
spawn.transform.before ... who=current state=... pos_bits=... rot_bits=...
spawn.transform.before ... who=new state=... pos_bits=... rot_bits=...
spawn.transform.after ... who=new state=... pos_bits=... rot_bits=...
spawn.transform.done ... copied_position=1 copied_rotation=1
spawn.done ... returned=1
```

- 若 `src_ok=0/dst_ok=0` 或 `spawn.transform.abort` → 说明 behavior+0x118 指针链假设不成立，
  日志会指出 state 读取失败；这是下一轮信息。
- 若 before=new 与 current 不同、after=new 等于 current、`done copied_...=1` → 位置复制成功。
  此时若出现第二个八云并摆脱 B2 的地形杀反馈，本步完成；若仍看不到，下一步查可见性/玩家槽位/组件。

## 验证状态

已构建、`RESULT PASS main=14 aux=3`、5 条 spawn exact AOB 在 `.org .text` 唯一、
`-Wall -Wextra` 无告警、宿主机 LoadProbe exit 0、独立 B4 日志创建成功。
未实机验证 B4；B3 0.3.0 的实机结论不成立（未运行）。
