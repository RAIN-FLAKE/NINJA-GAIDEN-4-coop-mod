# NG4 阶段 B · B3 中止记录与 B4 修正（2026-12-25）

## 1. B3 实机日志：根本没执行生成

`J:\SteamLibrary\steamapps\common\NINJAGAIDEN4\Ng4Coop\ng4-spawn-b3.log` 仅有 5962 字节、40 行。
主进程 pid 10540 于 13:56:09.558 启动：

```text
aob.summary main_unique=14/14 aux_unique=3/3 required_unique=6/6 all_unique=1 gate=PASS
aob.rule kind=spawn idx=00..02 ... status=OK
aob.rule kind=spawn idx=03 spawn_transform_position ... hits=1 ... status=OK
aob.rule kind=spawn idx=04 spawn_transform_rotation ... hits=1 ... status=OK
aob.rule kind=spawn idx=05 spawn_transform_state ... hits=0 first_rva=none required=1 status=MISS
spawn.aob.ready rules=6 all_unique=0
spawn.abort reason=route_aob_not_unique hooks_installed=0 attempted=0
```

随后日志里没有任何 `spawn.baseline/arm/begin`。`hooks_installed=0 attempted=0`，所以 B3
**没有安装任何 Hook、没有调用 0x12da2b0、没有复制 Transform**。用户所说“没有黑屏/失控/扣血，
也看不到第二个实体”是 B3 安全中止后的现象，不能作为 B3 的实验结论。

为什么 0x1272a10 的 12 字节 pattern 在 `.org` 的 `aob_verify.scan` 唯一命中 0x1272a10，
实际进程内存却 hits=0，原因尚未查明（可能运行时该小函数被改写/挂接）；不把猜测当结论。
但这只影响我们把该 helper 当 AOB 校验对象，不影响静态指针链和 setter 的运行时 AOB。

## 2. B4 的修正

- 删除 `spawn_transform_state` 规则（kSpawnRules 5 条）。
- 不再调用/扫描 0x1272a10。按它原来的静态逻辑直接读取：
  `holder = [behavior+0x110+8]`，`state = [holder+0x28]`；用 `SafeRead`/`ReadableRange`
  防护后返回 state。
- 仍使用运行时已命中 AOB 的 `0x1273990`（position）和 `0x1273930`（rotation）。
- 其余与 B3 相同：B2 的关卡内触发（首次主菜单只记 baseline；token/ctx 变化自动等 120 次回调；
  F8 兜底）、一次性 builder；然后在返回成功后立刻复制 Transform。

## 3. B4 制品

- `dist/Ng4SpawnB4-0.4.0.zip`：338,346 字节
  - SHA-256 `63452681C68FB7C40BC544612DE0E214702AAFB61B6F543743A9F67DDEA4B3`
- `build/spawn-b4/WINMM.dll`：908,800 字节
  - SHA-256 `6D98EF41CE92E0AEF4E693E85685B02BFF5ABD80F185AA11ED73D0658C9EE1E6`
- 日志：`Ng4Coop\ng4-spawn-b4.log`

构建验证：主14+辅3 `RESULT PASS main=14 aux=3`；5 条 spawn exact AOB 在 .org 唯一；
编译 `-Wall -Wextra` 无告警；宿主机 LoadProbe exit 0，B4 独立日志生成成功。

## 4. 下一次日志要看的

1. 确认 `spawn.aob.ready rules=5 all_unique=1` 与 `hook.ready count=4 ... spawn_b4_enabled=1`。
2. 确认 `spawn.arm reason=token_and_ctx_changed` → `spawn.begin` → `spawn.done returned=1`。
3. 新增 `spawn.transform.read ... src_ok=1 dst_ok=1`。
4. 比较 `spawn.transform.before who=current` 与 `who=new` 的 pos_bits/rot_bits；
   `spawn.transform.after who=new` 应等于 before current。
5. `spawn.transform.done copied_position=1 copied_rotation=1`。

如果 B4 执行且复制成功：观察是否出现第二个八云、是否还有 B2 的地形杀异常。若复制成功但
仍看不到人，下一步就查新 Entity 的可见性/玩家槽位/组件，不再把问题归为默认位置。
