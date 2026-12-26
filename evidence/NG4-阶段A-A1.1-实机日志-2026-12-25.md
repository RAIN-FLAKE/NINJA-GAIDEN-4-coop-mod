# NG4 阶段 A · A1.1 实机日志结果（2026-12-25）

原始文件：`J:\SteamLibrary\steamapps\common\NINJAGAIDEN4\Ng4Coop\ng4-diag-a1.log`
（97440 字节，448 行，末次写入 12:32:09；包含 A1.0 的旧记录和 A1.1 的新记录）。
本文件只记录 A1.1 主模块会话 pid 31892（12:25:47.539 起）。

## 1. 门控与 Hook：成功

```text
diag.session.start build=A1.1 diagnostic_version=1.0.1
main base=0x7ff63ee70000, SizeOfImage 0x2dda200, .text RVA 0x1000, size 0x20bfa00
dinput8=0x7ffec6520000 winmm_self=0x7fff0d8c0000
aob.summary main_unique=12/14 aux_unique=2/2 required_unique=5/5 all_unique=0 gate=PASS_WITH_ADVISORY
hook.install name=player_manager_update rva=0x62d460 stolen_bytes=18 trampoline=0x1dcb5a10000 status=OK
hook.install name=entity_slot_register  rva=0x1b54bf0 stolen_bytes=16 trampoline=0x1dcb5a20000 status=OK
hook.install name=pl0000_factory       rva=0x6151b0 stolen_bytes=15 trampoline=0x1dcb5a30000 status=OK
hook.ready count=3 observe_only=1 object_writes=0
```

- 必需规则均 `required=1 status=OK`：`player_manager_update`、`entity_slot_register`、`pl0000_factory` 和两条 aux。
- 没有 `hook.abort`、`hook.install_failed`、`exception.unhandled`。
- 运行环境（`.ng4mm/state.json`）：`desired/applied.enabledModIds = playable-ayane,
  seori-mode-unlocker, ng4-readonly-diag-a11`；`WINMM.dll` 属 A1.1，DINPUT8 仍属旧 Mod。

## 2. 两条 A1.0 MISS 的真正原因：AOB 含了 CC padding，不是旧 Mod 改写入口

A1.1 `aob.probe` 在预期 RVA dump 了 64 字节，入口本身完全正常：

### 2.1 `follow_npc_impl_update`，0x4EA830

原始 `.org` 模式长 41B；运行时 dump：

```text
40 53 48 83 ec 20 48 8b d9 e8 22 b4 e9 ff 48 8b cb 48 83 c4 20 5b
e9 05 00 00 00 90 72 22 57 6c 40 56 48 81 ec 00 01 00 00 80 b9 70 0a 00 00 00 ...
```

- 前 27 字节（包括 E8/E9 rel32）与 `.org` 一致；下一个函数仍从 `0x4EA850` 的
  `40 56 48 81 EC 00 01 00 00` 开始。
- 仅原模式在 `+27..+31` 的 5 个 `CC` padding，在运行时是 `90 72 22 57 6C`。
- 无 `patched=1`，不是 E9/FF25 入口跳转；**没有证据表明 DINPUT8/旧 Mod 改写了这个入口**。
- 修正 AOB：把这 5 个 padding 改成 `??`，保留前后函数字节以确保唯一。在 `.org` 仍唯一，并匹配运行时 dump。

### 2.2 `entity_slot_register_thunk`，0x1CF49F0

运行时 dump：

```text
4C 8B 89 D0 00 00 00 4C 8B 81 C8 00 00 00 E9 ED 01 E6 FF CC 49 8B C8 C5 EA 5C C3 ...
```

- 前 19 字节（含 E9 rel32）与 `.org` 一致；之后 `.org` 中的 13 个 `CC` padding 在运行时
  只有 1 个 CC，其后是有效指令，不能用作 AOB。
- 无入口跳转；不是旧 Mod 改写入口。
- 修正 AOB：只取前 19 字节（`4C 8B 89 ... E9 ?? ?? ?? ??`），在 `.org` 唯一，并匹配运行时 dump。

结论：**此前“旧 Mod 改写两处入口”的推断错误，已在 A1.1 证伪。** 修正后的
`aob_candidates.json` 由 `aob_verify.py` 重新生成，14 条均仍唯一（对应 pattern 见该 JSON）。

## 3. PM / Factory：取得实际运行中的 `Pl0000` 链路

`pm.enter` / `pm.state` 的调用者与 backtrace 固定：

```text
caller_rva=0x1267010
backtrace=0x1267010>0x126aa5f>0x126c9e9>0x102c66b>...
```

`pm.state` 中 `[PM+0x2238]` 从空变成有效 EntityId，共 3 个 changed=1 点：

| 时间 | pm call | EntityId store | token | entity | behavior | pl0000 | vtable_ok |
|---|---:|---|---|---|---|---|---|
| 12:25:57.602 | 166 | 0x37f68cb1900 | 0x01012ba1 (index 76705, gen1) | 0x37f943b1200 | 0x37f9434e380 | 0x37f943d0000 | 1 |
| 12:28:16.202 | 6021 | 0 | 0 | 0 | 0 | 0 | 0（active=1 的过渡帧） |
| 12:28:17.827 | 6085 | 0x37f68cb1900 | 0x01012540 (index 75072, gen1) | 0x37fa60acc00 | 0x37fa6100080 | 0x37fa62b3000 | 1 |

- 两次有效状态的 `vtable=0x7ff640fde688`，减主模块基址正好是 `0x216e688` = Pl0000 wrapper vtable。
- 12:28:15.669 有单帧 `store 旧 token` 但 `entity/behavior/pl0000` 为 0；12:28:16.202 `store/token` 为 0；
  12:28:17.827 恢复新 EntityId。这是同一会话中一次玩家重建/重载过渡。
- 全程最后 `diag.summary`：`pm_calls=15310 pm_logged=130 pm_pl0000=0x37fa62b3000 pm_vtable_ok=1
  entity_calls=1 factory_calls=2`（最后一条 `pm.state` call=15360）。
- `pm.state` 的 `active=0 mode=0x0` 大部分时间不变，不要把它解释成 PM 不工作；PM 回调计数持续增长。

### 3.1 `pl0000_factory` 两次调用（真实 Pl0000 创建）

| 时间 | call | caller_rva | out | holder | pl0000 | vtable_ok |
|---|---:|---|---|---|---|---|
| 12:25:57.585 | 1 | 0x10484c5 | 0x9cfb1fee60 | 0x37f94040450 | 0x37f943d0000 | 1 |
| 12:28:17.805 | 2 | 0x10484c5 | 0x9cfb2fee00 | 0x37fa6020d90 | 0x37fa62b3000 | 1 |

两次的 backtrace 完全相同：

```text
0x10484c5 > 0x104a4a2 > 0x1b7b2e1 > 0x1b7b7e0 > 0x1b7fdd9 >
0x12da739 > 0x12da2ed > 0x62ba58 > 0xc5f5b6 > 0x1bd692d >
0x1dd8d5d > 0x1bd8fb1
```

静态映射（返回地址→所在函数/调用点）：

| 帧返回地址 | 所在函数 | 备注 |
|---:|---|---|
| 0x10484c5 | 0x10484b0 | 通用 callback invoker，`call [rax+18]` 调类型工厂；已知 |
| 0x104a4a2 | 0x104a430 | 类型工厂 invoke，调用 0x10484b0；已知 |
| 0x1b7b2e1 | 0x1b7b200 | 在 0x1b7b2dc 调 0x104a430；函数内引用 `ComponentObjectBase` 类型记录 |
| 0x1b7b7e0 | 0x1b7b780 | 在 0x1b7b7db 调 0x1b7b200；`rcx+0xc8` / `rdx+0x28` 相等时跳过新建 |
| 0x1b7fdd9 | 0x1b7f790 | 0x1b7fdd4 call 0x1283300（`add rcx,0x10; jmp 0x1b7b780` 的 thunk） |
| 0x12da739 | 0x12da490 | 0x12da734 call 0x1283c50（`...; jmp 0x1b7f790` 的 thunk） |
| 0x12da2ed | 0x12da2b0 | 小包装；0x12da2e8 call 0x12da490 |
| 0x62ba58 | 0x62b9f0 | PlayerManager 的已注册回调；0x62ba53 call 0x12da2b0 |
| 0xc5f5b6 | 0xc5f2d0 | 间接调用 `call [rax]` → 回调 0x62b9f0 |
| 0x1bd692d | 0x1bd6840 | 0x1bd6928 call 0xc5f2d0 |
| 0x1dd8d5d | 0x1dd89d0 | 0x1dd8d58 call 0x1bd6840，循环遍历链表 |
| 0x1bd8fb1 | 0x1bd8f90 | 0x1bd8fac call 0x1dd89c0（同组迭代入口） |

高可信解释：`0x62b9f0` 的 callback 在运行时取/建 `Pl0000`，经过
`0x12da2b0 → 0x12da490 → 0x1b7f790 → 0x1b7b780 → 0x1b7b200 → 0x104a430 →`
类型工厂 callback `0x6151b0`。此后 17/22 ms 内 `pm.state` 就指向新 `Pl0000`。
这是**实际普通游戏运行中的 Pl0000 创建链**（已实机命中），而不是静态推测。

### 3.2 `entity_slot_register` 只命中 1 次，不是受控玩家

```text
call=1 caller_rva=0x126f6ec
backtrace=0x126f6ec>0x126f8e5>0x126f785>0x6b0225>0x104b420>0x1025ca6>0x101621c>0x1017f52>0x1f13ab6>...
entity=0x37f4a071400 store=0x37f4a0b3a00 ok=1
slot=0x37f66278d68 token=0x01000007 index=7 generation=1 active=1 slot_entity_ok=1 new_caller=1
```

- 整场只有这一条 `entity.register`；其 caller 0x126f6ec 与此前静态确认的 MainGameInstance
  创建 recipe `0x126F6A0 → 0x14BEE00 → 0x1CF49F0 → 0x1B54BF0` 一致，**不是**受控玩家的
  `0x37f943b1200` / `0x37fa60acc00`。
- 受控玩家的 store 是 `0x37f68cb1900`，token index 76705/75072；与这次登记的
  store `0x37f4a0b3a00`、index 7 不同。
- 因此之前把 `0x1B54BF0` 称为通用场景 Entity 入列入口是过度概括：至少要修正为
  **“MainGameInstance 这类实体的登记核心”**；普通场景/角色的 Entity 建表没有经过它，
  本轮没有抓到其创建 caller。需要下一步继续找真正的场景 entity/spawn 路径。

## 4. 下一步所需

- 14 条 AOB：`aob_verify.py` 已按 A1.1 的 dump 修正为 padding-independent 并重新验证；
  下次全 14 条应可 PASS（待实机再确认）。
- 下一步不再测一个“能挂 Hook 的地址”作为主要目标；要从工厂 backtrace 和
  `0x62b9f0` 的调用上下文继续静态追真正的 entity/owner 创建点；不允许把 MainGameInstance
  的 `0x1B54BF0` 命中误报成普通角色创建。
