# NG4 阶段 B · 生成试验 B1（一次性 Entity 创建）

日期：2026-12-25
适用游戏构建：22187166

## 这不是只读包

B1 是第一次**主动调用游戏创建函数**的功能实验。它会在当前受控角色稳定有效后，
按 `0x62b9f0` 的静态调用方式，自动调用一次通用 Entity builder：

```text
ctx      = 0xf17ea0(PM)
template = 0x12bf3c0(PM + 0x38)
newEntity = 0x12da2b0(ctx, template)
```

`0x12da2b0` → `0x12da490` → `0x12da350` 是 static 已还原的普通 Entity 创建包装，
随后通常进入 `0x1283c50 → … → 0x6151b0` 的 `Pl0000` 工厂链。

**B1 有崩溃风险；请先备份存档，或使用可丢弃的存档。**

## 它具体会做什么 / 不做什么

会做：

- 照旧安装 4 个只读观测 Hook 和 65536 条分配历史环；
- 在 `PlayerManager::update` 成功返回后，看到当前 EntityId 能解析、当前
  `Pl0000 vtable_ok=1` 时，记 `spawn.arm`，等待 **120 次 PlayerManager 回调**；
- 条件仍满足时，在同一个游戏线程调用一次 `0x12da2b0(ctx, template)`；
- 立即（FlushFileBuffers）记录调用前参数、返回值、vtable、EntityId 能否解析、
  新 `Pl0000` 的 vtable。

不会做：

- 不写 `PM+0x2238` / `PM+0x2240`，不替换当前受控玩家；
- 不循环、不定时重试、不二次触发；每个进程最多一次 `spawn.begin`；
- 不直接写对象内存、不联网、不碰 Steam/房间/UI；
- 其他模组（Playable Ayane、Seori 解锁等）保持你之前的设置即可。

触发条件里的 120 次 PM 回调是“当前角色有效后”的稳定等待，实际约数秒，不是墙钟定时。

## 制品

- `dist/Ng4SpawnB1-0.1.0.zip`：336,867 字节
  - SHA-256 `5C694B21786D262E5D89D00A17E4E8FF9F42DDDD84A6BD75782BB1F27D429B57`
- `build/spawn-b1/WINMM.dll`：904,704 字节
  - SHA-256 `9C3C30CD1CD112C18904B245E6A45C085B18F236048E04ABAB74D1FCB5494875`
- 清单 id `ng4-spawn-b1`，version 0.1.0，kind `ng4-steam-coop`，targetPath `WINMM.dll`

## 开始前

1. 关闭游戏。
2. 备份存档，或准备一个可丢弃的普通存档。不要使用极重要的存档。
3. 管理器里关闭旧测试包（如 A1.4）；启用本包
   **“NG4 阶段B · 生成试验 B1（一次性 Entity 创建）”**，应用。
4. 正常启动并读取普通存档，进入可操作地图后**站住不要动**，不需要按键、不要拍照模式。
5. 等待 `spawn.arm` 后自动尝试：约 120 次 PM 回调（数秒）。
6. 观察画面：是否出现第二个角色型 Entity/模型；是否卡死/崩溃。
7. 无论成功、无变化还是崩溃，发回：

```text
<游戏目录>\Ng4Coop\ng4-spawn-b1.log
```

如果游戏没崩且能看到第二个角色，附带截图最好。如果崩了，直接发日志，不要重开多次试验。

## 日志判读

门控应看到：

```text
aob.summary main_unique=14/14 aux_unique=3/3 required_unique=6/6 all_unique=1 gate=PASS
aob.rule kind=spawn idx=00 id=spawn_builder_12da2b0 ... status=OK
aob.rule kind=spawn idx=01 id=spawn_context_f17ea0 ... status=OK
aob.rule kind=spawn idx=02 id=spawn_template_12bf3c0 ... status=OK
spawn.aob.ready rules=3 all_unique=1 ...
spawn.config enabled=1 trigger=pm.update_after_original delay_calls=120 ... pm_write=0
hook.ready count=4 read_hooks=1 spawn_b1_enabled=1 object_writes=indirect_builder_once
```

随后（仅详细状态里）：

```text
spawn.arm call=... delay_calls=120 ...
spawn.begin ... pm=... current_entity=... current_pl0000=...
spawn.precondition ... ctx=... ctx_ok=1 template=... template_ok=1 ...
spawn.about_to_call ... builder_rva=0x12da2b0 ...
spawn.return ... new_entity=0x... same_as_current=0
spawn.entity ... vtable_rva=0x22e1e40 vtable_ok=1 ...
spawn.entity_id ... resolved_entity=... resolved_matches=1
spawn.pl0000 ... vtable_rva=0x216e688 vtable_ok=1
spawn.done ... returned=1
```

通过的最低标准（按重要性排序）：

1. `spawn.return new_entity` 非零；
2. `spawn.entity vtable_ok=1`，`vtable_rva=0x22e1e40`；
3. `spawn.entity_id resolved_matches=1`（新 Entity 的 EntityId 能解析回它自己）；
4. `spawn.pl0000 ... vtable_ok=1`（说明内部初始化确实为它创建了 Pl0000）；
5. 画面看到第二个角色型实体（模型/位置/控制器是否完整另说，属于下一步）。

异常判读：

- 出现 `spawn.abort reason=context_or_template_invalid`：说明该时刻取不到
  `ctx/template`，没有调用 builder；
- 最后一行是 `spawn.about_to_call`：调用内部崩溃，日志保留了全部入参；
- `spawn.return ... new_entity=0x0`：builder 返回空；
- `spawn.entity vtable_ok=0`、`spawn.entity_id resolved_matches=0` 或
  `spawn.pl0000 ... vtable_ok=0`：给出了新的精确失败层，下一步按该层继续。

## 已验证（宿主机）/未验证（实机）

已验证：

- C++ 编译，`-Wall -Wextra` 无告警；
- 原有 14 主 + 3 辅 AOB selftest `RESULT PASS main=14 aux=3`；
- 新增三条 exact AOB（`0x12da2b0` / `0xf17ea0` / `0x12bf3c0`）在 `.org .text` 各唯一命中；
- 宿主机 LoadProbe exit 0；独立日志文件可创建、worker 正常退出；
- 宿主机 failprobe 走完 25 秒扫描超时，未安装 Hook、未调用 builder，写入
  `hook.abort reason=required_aob_not_unique hooks_installed=0`。

未验证：静态候选 T1 在实机能否成功返回一个可用的新 Entity、是否会崩、是否可见、是否稳定。
这些正是 B1 这一次实机要回答的。
