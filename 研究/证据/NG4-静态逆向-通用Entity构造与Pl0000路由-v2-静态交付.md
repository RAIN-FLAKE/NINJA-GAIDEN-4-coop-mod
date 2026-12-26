# NG4 纯静态逆向 v2：普通 Entity 构造、调用入口与最小验证候选

日期：2026-12-25。范围：仅 `.org` 静态反汇编/数据引用。未启动游戏、未安装 Hook、
未写对象；A1.x 的实机记录只用于给静态结论标注可信度，不作为本报告的唯一依据。
机器可读路线 AOB：`研究/静态逆向/output/aob_static_route_candidates.json`
（6 条 exact-byte 模式，全部在 `.org .text` 唯一命中自己的 RVA）。

## 1. 结论摘要

1. 普通 Entity 的 vtable **`0x22e1e40`**、构造器 **`0x12839d0`**、分配/构造包装
   **`0x12da350`** 已由静态引用闭合；运行时只读日志又确认 `0x12da350` 返回对象的
   `vtable_rva` 正是 `0x22e1e40`。
2. `0x12da350` 只有三种静态调用返回点：`0x12da203` (`0x12da1c0`)、`0x12d4949`
   (`0x12d4920`)、`0x12da502` (`0x12da490`)。前两条分别偏向声音系统与 SceneObject
   行为/子对象工厂；第三条是通用 Entity builder，且同一函数后面就进入 `Pl0000` 工厂调用链。
3. `0x12da490` 是 variadic 形态的通用 builder（寄存器 4 参数 + 至少 2 个栈参数）；
   **`0x12da2b0` 是其最简单的两参数包装**：只保留 `rcx/rdx`，其余参数用零/本地缓冲补齐，
   返回新 `Entity*`。它有 178 个 call site，用于武器、装备以及 NPC 侧对象。
4. 找到一条明确的 NPC 侧静态入口：**`0x51d910` 用 `0x12da2b0` 创建普通 Entity，并给它
   命名为 `HelpNpcSpawner`**；由 `0x51f070` 在 `this+0x1e8` 的 EntityId 无法解析时调用。
5. 最终最小验证候选（尚未执行）：用 `0x62b9f0` 完全相同的静态取参方式
   `0x12da2b0(0xf17ea0(PM), 0x12bf3c0(PM+0x38))` 调一次 builder，检查返回的新 Entity
   是否获得新 EntityId 和 `Pl0000` 组件。它是“再建一个通用角色 Entity”的最小静态路线，
   不是原地改玩家对象。

可信度分级：**A** = 多路静态引用且实机只读验证；**B** = 唯一静态控制流+调用点；
**C** = 仍需验证的语义/时序假设。

## 2. 调用图（静态）

```text
                     0x104a430  (generic type-factory invoke)
                         ↑
0x12da490 (Entity builder) -> 0x12da350 (alloc/ctor 0x870) -> 0x12839d0 (vptr=0x22e1e40)
   |  0x12da4fd call           (r8=arg5)
   |  0x12da734 call 0x1283c50
   |       → 0x1b7f790 → 0x1b7b780 → 0x1b7b200 → 0x104a430 → 0x6151b0 (Pl0000)
   |  返回地址 0x12da739 出现在实机工厂 backtrace 的第 5 帧
   |
   ├─ caller 0x12da2e8 (wrapper 0x12da2b0; 178 call sites)
   │      e.g. 0x51d910 -> 命名 HelpNpcSpawner
   │           e.g. 0x62b9f0 (PlayerManager callback) -> 0x12da2b0
   ├─ caller 0x12da338 (wrapper 0x12da300; 22 call sites in 0x1ba3b9 only)
   └─ caller 0x12dac04 (0x12da490 self recursion; array step +0xe8)

0x12da1c0 (9 callers: SoundObject/SoundAreaEmitter/InstancedMusicListener/...)
   → 0x12da350

0x12d5660 (callback wrapper) → 0x12d4920 → 0x12da350
   0x12d5660 address taken at 0x12dd4ef in 0x12dd2c0 (function references
   "SceneObject::updateBehavior()")
```

## 3. `0x12da490` 的参数/ABI（Windows x64）

函数范围 `0x12da490..0x12dacaa`。入口：

```text
[rsp+0x28] (arg5) → mov rbx,[rbp+0x1b0]
[rsp+0x30] (arg6) → read at [rbp+0x1b8] after 0x1283c50
rcx=arg1, rdx=arg2, r8=arg3, r9=arg4
```

- `0x12da4df call 0x102f5a0`：清零 16B 后调用函数指针 `[0x20C2168]`，生成一个新 GUID；
  `0x1027110` 用 `"{:08x}-{:08x}-{:08x}-{:08x}"` 格式化它。该 GUID 指针（不是类型 ID）
  被传给 `0x12da350` 的 `rdx`。
- `0x12da4fd call 0x12da350(rcx=原 rcx, rdx=&GUID, r8=arg5)`。返回 `r12 = 新 Entity*`。
- `0x12da734 call 0x1283c50(rcx=r12, rdx=原 rdx, r8=原 r8, r9=原 r9, 栈参数...)`；
  `0x1283c50` 是 thunk：`add rcx,0x10; jmp 0x1b7f790`（并处理一个栈字节参数）。
- 0x12da739 之后检查 arg6 等条件继续后处理；arg5/arg6 是真实参数，不能只按 4 参数调用。
- 0x12da490 的返回为新 Entity*。

**`0x12da2b0`（极简包装）**：

```text
sub rsp,0x68
r8  = &rsp-local [-0x28] (zeroed)
r9  = &rsp-local [-0x38] (zeroed)
arg5=0, arg6=0, arg7..arg10=0
call 0x12da490(rcx=进入的 rcx, rdx=进入的 rdx)
return rax
```

它**忽略进入的 r8/r9**，只传递 rcx/rdx。C 原型最贴近：
`void* __fastcall CreateEntityFromTemplate(void* rcx_context, void* rdx_template)`。

`0x12da300` 是第二个包装，把进入的 r8 放到 arg5（22 个调用点都来自 0x1ba3b9）。

## 4. 三个 call site 的直接证据与可信度

| caller 返回 RVA | 对应调用点及函数 | 静态判断 | 可信度 |
|---:|---|---|---|
| `0x12da203` | `0x12da1fe` in `0x12da1c0` | 9 个 caller 的字符串/访问器属于声音对象；不是 NPC 首选 | B（归属高，名称不是官方符号） |
| `0x12d4949` | `0x12d4944` in `0x12d4920`（由 0x12d5660 回调调用） | 0x12d5660 的地址在 `0x12dd2c0` 被取作回调，函数含 `SceneObject::updateBehavior()`；像 SceneObject 行为/子对象工厂 | B |
| `0x12da502` | `0x12da4fd` in `0x12da490` | 通用 builder；`Pl0000` 工厂的实机 backtrace 里出现其返回地址 `0x12da739` | A |

此外 `0x12da2b0` 的实际调用量最大来源（静态 178 个 call site）包括武器系统
`0x60374f`（25 个 call site，含 `Wp0010` 等武器名字）与 `0x1ba3b9`（装备/武器），
证明它不是“只给玩家重生用”的专用函数。

## 5. NPC side：NpcSpawner 类型记录与 HelpNpcSpawner 路径

类型注册回调（反射登记函数，不是 spawn 方法本身）：

| 类 | RVA | 静态属性线索 |
|---|---:|---|
| `app::npc::NpcSpawner` | `0x4f49d0` | Category/Name/BehaviorNpcCallObject |
| `app::npc::NpcSpawnerRouteModule` | `0x4fe740` | RouteEntity/RouteSet/IsLoop |
| `app::npc::NpcSpawnerFirstPerformanceModule` | `0x4fc5c0` | 首演模块 |
| `app::npc::NpcSpawnerTalkModule` | `0x501130` | Talk 模块 |
| `app::npc::NpcSpawnerComponent` | `0x504110` | IdleMotion/CharacterSet |
| `app::npc::NpcSpawnerComponentBase` | `0x507220` | Base |

没有 `.?AVNpcSpawner*` 的完整类 RTTI 名，不能直接用 RTTI 找 vtable；下一步从这些
注册函数写出的 type record / accessor callbacks 反推，而不是猜测 vtable。

**已确认的 NPC 侧通用 Entity 创建点**（这是报告里最强的 Npc 业务关联）：

```text
0x51f070 (检查 this+0x1e8 的 EntityId)
  └─ 0x1272880(this+0x1e8)==0 → 0x51f0bd call 0x51d910(this, &outEntityId)
        0x51d99e: rdx = 0x12bf3c0(this+0x208)  // 模板
        0x51d9ac: rax = 0x12da2b0(上下文对象 rdi, 模板 rdx)   // ← 普通 Entity 创建
        0x51d9b4: 0x1283eb0(rax) → 新 Entity 的 EntityId
        0x51d9d2: 0x1272880 → Entity*
        0x51d9e3..0x51da2c: 构造栈字符串 "HelpNpcSpawner"
        0x51da2c: 0x1284480(entity, "HelpNpcSpawner")
        0x51da72..0x51da83: 0x512670(&EntityId) → 组件；word [组件+0x301]=0x100
        返回 EntityId（0x51f070 写回 this+0x1e8）
0x51f070 的唯一 caller 是 0x51e80e（函数 0x51df40）
0x51df40 的唯一 caller 是 0x51f7d0 的 0x51f7d9（薄包装）
```

证据等级：调用点、返回对象、字符串写入、`0x12da2b0` 调用本身是 **B/A**；
“它是否已经等于生成可见 NPC”仍是 **C**——目前只看到它创建/命名 `HelpNpcSpawner`
实体并设置组件字段，尚未看到后续触发一个可见 NPC。

## 6. 明确的最终最小验证候选（尚未执行）

**候选 T1：按 PlayerManager 的原路径再调一次通用 Entity builder。**
这是由 0x62b9f0 的静态指令（不是猜测）直接给出的最小调用：

```text
rcx: PM*                       (已知：PM update 的 this；或从已实现 Hook 获得)
ctx      = 0xf17ea0(PM)        // PM owner Entity → 0xf17d60 活动 SceneContext；可空检查
template = 0x12bf3c0(PM+0x38)  // [PM+0x38] 的 +0x90；可空检查
newEntity = 0x12da2b0(ctx, template)   // 只调一次
```

预期（静态）：走 `0x12da2b0 → 0x12da490 → 0x12da350` 分配新 0x870 Entity，随后
`0x1283c50→…→0x6151b0` 创建其 `Pl0000`，并返回新 Entity*；**不写 PM+0x2238**，
所以不会替换当前受控玩家。判定需要看返回 Entity 是否非空、是否非等于当前 player entity、
其 vtable/EntityId 是否合法。

这是“最小验证候选”，不是“已证实可生成”。残余不确定项（必须写进验证日志）：

- `0x12da2b0` 是否可脱离 `0x62b9f0` 的触发上下文在任意地图调用（静态上只知入参两指针）；
- 返回 Entity 的引用所有权/场景插入是否自动完成（0x12da490 后续调用了大量子系统）；
- template 指向的是玩家默认模板，复用是否会产生第二套合法组件；是否会因单例检查失败；
- 不保证可见模型/控制器/相机隔离/敌人伤害——那是通过后的后续验证。

**候选 T2（更 NPC 专属，但上下文更复杂）**：`0x51d910(this, outId)` 创建
`HelpNpcSpawner` 的路径。需要先知道 `0x51f070` 的 `this`（HelpNPC 管理器对象）如何静态取得；
在不知道 `this` 前不选为主候选。

## 7. 完整 AOB（静态路线）

通过 `aob_verify.scan` 在 `.org .text` 逐条验证、均为精确唯一; 完整串在
`output/aob_static_route_candidates.json`。摘要：

| RVA | 唯一前缀长度 | 16 进制前缀（截断，完整见 JSON） |
|---:|---:|---|
| `0x12da2b0` | 16 | `4C 8B DC 48 83 EC 68 48 8B 05 02 2C 3E 01 48 33` |
| `0x12da490` | 32 | `40 55 53 56 57 41 54 41 55 41 56 41 57 48 8D AC 24 B8 FE FF FF 48 81 EC 48 02 00 00 48 8B 05 0D` |
| `0xf17ea0` | 16 | `48 83 EC 28 E8 E7 94 35 00 48 85 C0 75 05 48 83` |
| `0x12bf3c0` | 16 | `48 8B 01 48 85 C0 74 07 48 05 90 00 00 00 C3 E9` |
| `0x51d910` | 22 | `48 89 5C 24 18 48 89 6C 24 20 56 57 41 56 48 83 EC 60 48 8B 05 97` |
| `0x51f070` | 27 | `48 89 5C 24 18 55 56 57 41 54 41 55 41 56 41 57 48 81 EC B0 00 00 00 48 8B 05 32` |

这些是**版本钉死的 exact pattern**，不是像先前 AOB 那样带 `??` 的宽松模式；用于确认同一
`.org` 版本内定位。已有 `0x12da350` 的 27B 通配独立 pattern 在 `aob_aux_candidates.json`。

## 8. 仍未证明 / 不做的事

- 没有执行任何 `0x12da2b0` / `0x12da490` / `0x6151b0` 调用，没有安装生成测试包。
- 没有确定 `0x51d910` 之后由谁真正触发可见 NPC 生成，也没有找到 `NpcSpawnerComponent`
  某个公开 spawn 方法；只把 HelpNpcSpawner 作为 NPC 侧强线索。
- 没有把 `0x12d4920` 的行为当成 NPC spawn（目前证据指向 SceneObject 行为子对象）。

结论：纯静态已能给出可验证的候选（T1），并留下精确 ABI/入口/AOB/证据级别；
不建议在没检查 T1 运行前把本报告当作“NPC 已生成成功”。
