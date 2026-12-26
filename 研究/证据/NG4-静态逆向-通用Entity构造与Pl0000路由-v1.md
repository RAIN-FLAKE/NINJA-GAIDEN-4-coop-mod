# NG4 纯静态：普通 Entity 构造与 Pl0000 创建路由（v1 工作稿）

范围：只读 `.org` 静态反汇编/数据引用；不依赖 A1.x 的实例地址。运行时日志只用于
确认 `entity_vtable_rva=0x22e1e40` / `0x12da350` 的行为，不代表本稿把实例当入口。

## 1. 已闭合的静态事实

| 层 | RVA / 值 | 证据 |
|---|---|---|
| 普通 Entity vtable | `0x22e1e40` | A1.3 实机；`0x12839d0` 在 `0x12839dd lea rax,[rip+...]` 后 `mov [rcx],rax` |
| Entity 构造器 | `0x12839d0` | 唯一直接 caller `0x12da394` |
| Entity 分配/构造包装 | `0x12da350` | `mov ecx,0x870; call 0xfec6d0`；`call 0x12839d0`；返回新 Entity；AOB: `48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 41 56 41 57 48 83 EC 50 4D 8B F0`（27B，`.org` 唯一） |
| 分配器的 caller 调用点 | `0x12da203`, `0x12d4949`, `0x12da502` | 代码 xref；实机 A1.4 三种 caller 都出现（178 / 7219 / 79 次） |
| 对应外层函数 | `0x12da1c0`, `0x12d4920`, `0x12da490`（以及 `0x12da2b0` 的转发） | 见下 |
| 普通 Entity 初始化链 | `0x12da490` 内 `0x12da734 call 0x1283c50`（`add rcx,0x10; jmp 0x1b7f790`） | 接着 `0x1b7f790→0x1b7b780→0x1b7b200→0x104a430→0x6151b0`；返回地址 `0x12da739` 在实机工厂 backtrace 中 |
| Pl0000 vtable | `0x216e688` | 静态 vtable；实机 `pm.state vtable_ok=1` |
| Pl0000 工厂 | `0x6151b0` | 已有 AOB/实机 2 次命中，返回 `vtable=0x216e688` |

结论：`0x12da350` 的调用面比“角色专属”更广；普通 Entity 的建表不是 `0x1B54BF0`，
而是这条 `0x12da350 → 0x12839d0`（构造/vtable设置）路线。`0x1B54BF0` 只观察到 MainGameInstance。

## 2. `0x12da490` 的调用结构与参数

- 函数范围 `0x12da490..0x12dacaa`（`ng4re` CHAININFO 合并后）。
- 入口保存：`r13=rdx`、`rdi=rcx`、`[rsp+0x40]=r8`、`[rbp+0xf0]=r9`。
  因为 `push`/`lea rbp`/`sub rsp` 栈布局，`[rbp+0x1b0]` = **第 5 个参数**，
  `[rbp+0x1b8]` = 第 6 个参数。函数不是“只有 4 个寄存器参数”。
- 开头 `0x12da4df call 0x102f5a0`：清零 16B 后调用 `[0x20C2168]` 指向的生成器，
  生成一个 **新 GUID**（由 `0x1027110` 用格式 `"{:08x}-{:08x}-{:08x}-{:08x}"` 转字符串）。
  所以传给 `0x12da350` 的 rdx 是“新 GUID/名字缓冲”，不是类型 key。
- `0x12da4fd call 0x12da350` 的实参：`rcx=原 rcx`，`rdx=&local_guid`，`r8=arg5`。
- `0x12da734 call 0x1283c50` 的实参：`rcx=新 Entity`，`rdx=原 rdx`，`r8=原 r8`，
  `r9=原 r9`，另有栈参数（`[rsp+0x20]=1` 等）。随后读取 `arg6`（`[rbp+0x1b8]`）并继续初始化。
- `0x12da2b0`（0x12da2b0..0x12da2ff）是薄包装：只保留进入的 `rcx/rdx`，用
  本地零缓冲填充 `r8/r9/arg5/arg6/...` 后 `call 0x12da490`；没有别的副作用。它被 **178 个 call site**
  使用（武器/装备等各类对象创建）。`0x12da300` 是第二个同型包装：保留进入的 `r8`
  放到 arg5，调用点 22 个都在 `0x1ba3b9` 内。
- `0x12da490` 的 3 个 caller 调用点：`0x12da2e8`（0x12da2b0 中）、`0x12da338`（0x12da300 中）、
  `0x12dac04`（0x12da490 自身，循环创建数组，`add rbx,0xe8; add rdi,0xe8`）。后一个是内部批量分支，
  不是独立业务入口。

## 3. 另外两个 Entity 构造入口

- `0x12da1c0`（→0x12da350）：直接 caller 函数 9 个，字符串指向 SoundObject / SoundAreaEmitter /
  InstancedMusicListener / ListenerPreset 等音频对象。不是 NPC 的首选入口。
- `0x12d4920`（→0x12da350）：唯一直接 caller 是 0x12d5660 的薄包装（`mov rax,[rcx+8];
  mov rcx,[rsp+0x30]; r9b=[r9]; call`）。函数指针没有在 .rdata 中找到普通 vtable/直接 xref，
  还需静态追其用途。A1.4 实机来它的调用最多（7219 次），不能忽略。

### 3.1 Round 2：`0x12d5660 / 0x12d4920` 属 `SceneObject::updateBehavior` 相关回调

- `xrefs.json` 的 `refs` 中找到 `0x12dd4ef` 对 `0x12d5660` 的代码引用（`lea rcx,[rip-0x7e96]`）。
  它在函数 `0x12dd2c0..0x12dd7e8` 内；该函数直接引用字符串 `SceneObject::updateBehavior()`。
- 在 `0x12dd4e3` 附近它把 `r12+0x22e8818`（一个函数/回调表，条目含 `+0x18` 等）
  和 `0x12d5660` 写入栈对象，再进行闭包/回调构造、`call [rax+0x18]` / `call r8`
  等间接分发；`0x22e8818` 区段的可读字符串/表项显示它是 CRTP/事件回调表，不是普通数据。
- `0x12d5660` 自己的代码只有：取 `[rcx+8]` 放入栈输出指针、读 `[r9]` 字节、`call 0x12d4920`。
  `0x12d4920` 用父对象 `[rcx]` 和模板 `[r8]` 调 `0x12da350`，若 `[r8]==0` 还从父对象
  `+0x2c8` 的变换数据拷贝到新 Entity；最后可能把新对象放回 `[rcx]+0x330`。
  这形态像 **SceneObject 行为/子对象工厂**：由 `SceneObject::updateBehavior()` 的回调上下文触发。
- 结论（中高可信）：这条 7219 次的高频分配属于 SceneObject 行为链路，不能直接当 NPC spawn API；
  它是“父对象已经存在时，从模板创建子/附属 Entity”的一类 helper。后续可作实体结构参考，
  但不是第一候选的玩家/NPC 业务入口。

### 3.2 NpcSpawner 类型记录位置（已定位，尚未追方法）

以下 type 注册回调指向类名/属性，说明它们只是反射登记函数，不是 spawn 函数本身：

| 类 | 注册回调 RVA | 主要属性/线索 |
|---|---:|---|
| `app::npc::NpcSpawner` | `0x4f49d0` | `BehaviorNpcCallObject`、Category、Name |
| `app::npc::NpcSpawnerRouteModule` | `0x4fe740` | RouteEntity、RouteSet、IsLoop |
| `app::npc::NpcSpawnerFirstPerformanceModule` | `0x4fc5c0` | FirstPerformance |
| `app::npc::NpcSpawnerTalkModule` | `0x501130` | Talk 模块 |
| `app::npc::NpcSpawnerComponent` | `0x504110` | IdleMotion、CharacterSet |
| `app::npc::NpcSpawnerComponentBase` | `0x507220` | Base |

静态字符串还找到了 `NpcSpawner` 的 type-name 字段 `0x214e120`、`0x214e5b8`（app::npc::NpcSpawnerComponent）
等；`.org` 中未见 `.?AVNpcSpawner*` 的类 RTTI 描述，所以下一步不能直接靠 RTTI 拿 vtable，
要从注册回调里写入的类型记录/访问器回调反推，或利用已引用 `NpcSpawner` 类型记录的数据结构。

### 3.3 找到直接调用 0x12da2b0 的 NPC 侧入口：`HelpNpcSpawner` 对象创建

在 0x12da2b0 的 133 个不同 caller 函数中，`0x51d910` 是唯一带明确 NPC 名称的创建路径：

```text
0x51d910（func 0x51d910..0x51dad1）
  0x51d99e  lev r14? 保存的 this+0x208 → 0x12bf3c0 → rdx(模板)
  0x51d9ac  call 0x12da2b0(rcx=扫描到的对象, rdx=模板)
  0x51d9b4  call 0x1283eb0 → 取得新 Entity 的 EntityId
  0x51d9d2  call 0x1272880 → 解出 Entity*
  0x51d9e3..0x51da2c  构造栈字符串 "HelpNpcSpawner"（从 0x2152690 逐段拷贝）
  0x51da2c  call 0x1284480(entity, "HelpNpcSpawner")
  0x51da72..0x51da83  0x512670(&EntityId) 得到组件；若非空：word [组件+0x301]=0x100
  返回 EntityId
```

- 函数在 `0x51d93e..0x51d998` 先查 `this+0x208` 的某个句柄/扫描活动 SceneObjectState 列表；
  若 `this+0x1e8` 已有可解析 EntityId 则不创建，否则调用 `0x51d910` 创建并保存。
- 唯一直接 caller 调用点 `0x51f0bd` 位于 `0x51f070`：先用 `0x1272880(this+0x1e8)` 查，空则
  `0x51d910(this,&out)`，把返回 EntityId 写回 `this+0x1e8`，再 `0x12ec860`/`0x1273990`/`0x1273930`
  设置变换等。
- `0x51f070` 自身只有 `0x51e80e` 一个直接 caller（`0x51df40` 大函数内）；`0x51df40` 的 caller
  是薄包装 `0x51f7d0`（`call 0x51df40; jmp 0x3f16a0`）。暂未确定这条“helper NPC”链的最终
  玩家触发条件，但它 static 地证明了：**NPC/Help 类业务确实能直接复用 0x12da2b0，
  且该调用返回的是普通 0x870 Entity + 独立 EntityId。**

因此当前优先静态入口变为：弄清 `0x51f070` 的 `this`（某种 HelpNpc 管理器）与
`0x51d910` 的调用前置；它可能是“调用一次即生成一个 HelpNpcSpawner 对象”的路径。
仍需检查它后续是否真正 spawn 一个可见 NPC，还是只建立 spawner 数据/服务对象。

## 4. 接下来（均为静态）

1. 还原 `0x12da2b0(ctx,rdx)` 的 `rdx` 与 `ctx` 来源语义（在 0x62b9f0 的调用中，`ctx` 来自
   0xf17ea0(PM) → 0x1271390 → 0xf17d60 的“活动场景上下文”，`rdx` 来自
   `0x12bf3c0(PM+0x38)` 返回的 `[ptr]+0x90`）。检查该函数是否只创建、是否自动挂场景/生命周期。
2. 追 0x12d5660/0x12d4920（调用量最大）的静态调用来源，确认是否 NPC/关卡加载器在用。
3. 从 NpcSpawner 类型注册回调（`0x4f49d0` NpcSpawner、`0x504110` NpcSpawnerComponent、
   `0x4fe740` NpcSpawnerRouteModule、`0x4fc5c0` FirstPerformance、`0x501130` Talk、
   `0x507220` Base）追它们的方法/vtable/spawn 路径，交叉验证是否落到上述构造入口。
4. 最后把可调用的 candidate 函数、ABI、需要的数据（如何从 PlayerManager/场景取得）以及
   风险假设整理成静态候选报告；不先做新测试包。

本稿是工作稿，未将任何内容标记为“实机可生成成功”。
