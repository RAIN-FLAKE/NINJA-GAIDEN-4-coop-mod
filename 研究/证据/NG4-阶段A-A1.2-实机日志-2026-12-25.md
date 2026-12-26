# NG4 阶段 A · A1.2 深栈实机结果（2026-12-25）

原始日志：`J:\SteamLibrary\steamapps\common\NINJAGAIDEN4\Ng4Coop\ng4-diag-a1.log`
（139975 字节，641 行，最后写入 12:47:11；含 A1.0/A1.1/A1.2 所有历史）。
A1.2 主模块会话：pid 7172，12:44:40.899 开始，至 12:47:11 左右正常结束；
之后没有 `exception.unhandled` / `hook.abort` / `hook.failed`。

## 1. 修正后的 AOB 全表在此次游戏版本中 14/14 通过

```text
build=A1.2 diagnostic_version=1.0.2
main base=0x7ff63ee70000, text_rva=0x1000, text_size=0x20bfa00
dinput8=0x7ffec3340000, winmm_self=0x7ffede6d0000
aob.summary main_unique=14/14 aux_unique=2/2 required_unique=5/5 all_unique=1 gate=PASS
hook.install name=player_manager_update rva=0x62d460 stolen_bytes=18 trampoline=0x1a777370000 status=OK
hook.install name=entity_slot_register  rva=0x1b54bf0 stolen_bytes=16 trampoline=0x1a777b90000 status=OK
hook.install name=pl0000_factory       rva=0x6151b0 stolen_bytes=15 trampoline=0x1a777ba0000 status=OK
hook.ready count=3 observe_only=1 object_writes=0
```

- A1.1 修正的两条 AOB（`0x4EA830` 的 padding 通配、`0x1CF49F0` 的 19B 前缀）均 `hits=1 status=OK`。
- 两条 aux 仍 OK。最终 `diag.summary`：`pm_calls=6150 pm_logged=56 ... entity_calls=1 factory_calls=2`。

## 2. `entity.register` 再一次只有 1 次，并证实是 MainGameInstance 类对象

```text
tid=12500 call=1 caller_rva=0x126f6ec
backtrace=0x126f6ec>0x126f8e5>0x126f785>0x6b0225>0x104b420>0x1025ca6>0x101621c>0x1017f52>0x1f13ab6>0xffffffffffffffff>0xffffffffffffffff
entity=0x5e4ee071400 entity_vtable=0x7ff641196128 entity_vtable_rva=0x2326128
store=0x5e4ee0b3a00 ok=1 slot=0x5e50a278d68 token=0x01000007 index=7 generation=1 active=1 slot_entity_ok=1 new_caller=1
```

- 静态已知 `0x2326128` 是 `pt::engine::game::MainGameInstance` 的 vtable（0x126F6A0 创建的对象）。
  本次读到相同 RVA，**实机确认**此次唯一登记是 MainGameInstance，不是受控玩家。
- 受控玩家 token index 76705/75168，store 是 `0x5e50e2e0c00`；与这个 store/token 不同。
- 因此修正结论：`0x1B54BF0` 在本次会话只观察到 MainGameInstance 一次；**普通场景/角色的
  Entity 建表并不经过这个 Hook**，上一轮把它当“通用实体入列入口”是过度概括。

## 3. 24 帧 backtrace：两次 Pl0000 工厂调用来自两条不同调用链

### 3.1 调用 1：`12:44:50.313`，tid 8892，`pl0000=0x5e548400000`

32 位（这里只列模块内）返回地址链（前 12 帧与 A1.1 相同，后面是新扩展）：

```text
0x10484c5>0x104a4a2>0x1b7b2e1>0x1b7b7e0>0x1b7fdd9>0x12da739>0x12da2ed>
0x62ba58>0xc5f5b6>0x1bd692d>0x1dd8d5d>0x1bd8fb1>
0x1267010>0x126aa5f>0x126c9e9>0x102c66b>0xffffffffffffffff>0xffffffffffffffff
```

18ms 后 (12:44:50.322) pm.state call=182：token `0x01012ba1` (index76705,gen1) →
entity `0x5e548361400`, behavior `0x5e548351280`, Pl0000 `0x5e548400000`，`vtable_ok=1`。
扩展帧 `0x1267010...0x102c66b` 与 PM update 的通用调度链相同形式，证明第一路创建发生在
该通用回调调度上下文中；它**不是**唯一一次创建路径。

### 3.2 调用 2：`12:45:13.412`，tid 27860，`pl0000=0x5e54a277000`（关键新发现）

`out=0x82768fe270 holder=0x5e54a030780`。backtrace（24 帧上限，含两个 unwind 空槽）：

```text
0x10484c5>0x104a4a2>0x1b7b2e1>0x1b7b7e0>0x1b7fdd9>0x12da739>0x12da2ed>
0x62ba58>0x1bd4a78>0x62b994>0x1bd4a78>0x62cbe2>0xffffffffffffffff>0xffffffffffffffff>
0x62d354>0x1a76e6>0x8d1e8e>0x8d1e28>0x4ed7aa>0x12dfc26>0x12e0c49>
0x12e0044>0x1b8cfe7>0x1296c03
```

10ms 后 (12:45:13.422) pm.state call=1449：store `0x5e50e2e0c00`,
token `0x010125a0` (index75168,gen1) → entity `0x5e54a1f1000`,
behavior `0x5e54a3f8d80`, Pl0000 `0x5e54a277000`, `vtable_ok=1`。
之前 12:45:13.188 的 pm.state call=1440 显示旧 EntityId 的 lookup 已归零（entity/behavior/pl0000=0）。

静态映射（返回值→函数/调用点）：

| 返回 RVA | 所在函数 | 现场/作用 |
|---:|---|---|
| `0x62ba58` | `0x62b9f0` | `0x62ba53 call 0x12da2b0` 后；创建 Pl0000 的公共内段 |
| `0x1bd4a78` | `0x1bd4a00` | `0x1bd4a75 call r8` 后；回调分发函数，调用 0x62b9f0 |
| `0x62b994` | `0x62b8a0` | `0x62b98f call 0x12bf190` 后 |
| `0x1bd4a78` | `0x1bd4a00` | 又一次回调分发 |
| `0x62cbe2` | `0x62c370` | `0x62cbdd call 0x12bf190` 后；此函数引用 `Player_Ryu`、`NewPlayer` 等模型/角色刷新字符串 |
| 两个 `0xffff...` | 无 | `CaptureStackBackTrace` 的 unwind 空槽，不是代码地址 |
| `0x62d354` | `0x62d130` | `0x62d34f call 0x62c370`；此函数调用 0x628900（YKM/RYU）并处理角色模型/状态刷新 |
| `0x1a76e6` | `0x1a75c0` | `0x1a76e4 call rdx`；遍历并触发一组回调 |
| `0x8d1e8e` | `0x8d1e40` | `0x8d1e89 call 0x1a75c0` 后 |
| `0x8d1e28` | `0x8d1db0` | `0x8d1e23 call 0x8d1e40` 后；`[+0x280]==5` 分支入口 |
| `0x4ed7aa` | `0x4ed680` | 通过回调成员 `[rcx+0x30]/[rcx+0x38]` 间接调用，返回后进入上层 |
| `0x12dfc26` | `0x12dfbe0` | `0x12dfc21 call 0x4ed680` 后；本函数写 `[rdi+0x280]=esi` |
| `0x12e0c49` | `0x12e0a00` | `0x12e0c44 call 0x12dfbe0` 前设置 `edx=5`，即把状态设为 5 |
| `0x12e0044` | `0x12dff40` | `0x12e003f call 0x12e0a00` 后 |
| `0x1b8cfe7` | `0x1b8cfc0` | `0x1b8cfe2 call 0x12dff40` 后 |
| `0x1296c03` | `0x1296ba0` | 遍历一个容器元素后 `call r8` 的返回；24 帧上限到此 |

关键语义证据：

- `0x8d1db0` 引用了类型记录 `0x21AFB00` = GUID `7dc58181...` + 
  ASCII `pt::engine::game::SceneObjectState`。
- `0x12dfbe0` 是写入 `[obj+0x280]=esi` 的状态 setter；`0x12e0c44` 的调用参数是 `edx=5`。
- `0x62d130`/`0x62c370` 与已知 `0x628900`(YKM/RYU)、`0x629610`(模型索引)、
  `0x62b8a0`(注册 0x62b9f0 闭包) 相连；`0x62c370` 引用 `Player_Ryu`、`NewPlayer` 等字样。
- `0x12bf190` 是 thunk：`mov rcx,[rcx]; test rcx; jne -> jmp 0x1bd4a00`；`0x1bd4a00` 走
  `... call r8` 回调分发。故 `0x62b8a0`/`0x62c370` 通过它调用登记的 0x62b9f0 callback。

**结论（高可信）**：第二路 `Pl0000` 创建发生在
**`SceneObjectState` 被设为 5 → 0x8d1db0 → 0x8d1e40 → 0x1a75c0 → 0x62d130 → 0x62c370 → 回调分发 → 0x62b9f0 → 工厂`**
的玩家状态/模型刷新链中。它不是在随意时刻可调的通用 spawn 调用；要朝“生成额外角色”前进，
还需要沿这个状态链向上一层找创建 Entity/owner 的入口，或确认 0x62d130 的入参和 EntityId
来源。当前 24 帧到 `0x1296c03` 截止，上游调用者仍未看到。

## 4. 至此的结论

- 读取/解析/工厂/只读 Hook 全链路在实机已成立，AOB 全表已按真实字节修正且 14/14 PASS。
- `0x1B54BF0` 本轮仍只命中 MainGameInstance（vtable_rva=0x2326128）；**普通场景 Entity 的
  创建入口仍未找到**，原“通用 EntityList 注册路径已闭合”只能对 MainGameInstance 类有效。
- 下一目标是**静态追 SceneObjectState=5 / 0x62d130 / 0x62c370 及 0x62b9f0 的 EntityId 来源**，
  判断是否能安全复用来建造第二个 Entity/Pl0000；在确认之前仍不要上生成测试。
