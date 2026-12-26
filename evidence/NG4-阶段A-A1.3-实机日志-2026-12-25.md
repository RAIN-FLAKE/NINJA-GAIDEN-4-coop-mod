# NG4 阶段 A · A1.3 实机结果与 Entity 分配入口线索（2026-12-25）

原始日志：`J:\SteamLibrary\steamapps\common\NINJAGAIDEN4\Ng4Coop\ng4-diag-a1.log`
（174233 字节、787 行；A1.3 主模块 pid 5520，12:54:36.856 起，最后日志 12:56:23.755）。
A1.3 主模块期间无 abort / 无 exception.unhandled。

## 1. A1.3 实测摘要

- `aob.summary main_unique=14/14 aux_unique=2/2 required_unique=5/5 all_unique=1 gate=PASS`
- 三条 `hook.install ... status=OK`；`hook.ready count=3 observe_only=1 object_writes=0`
- `entity.register` 仍只有 1 次（MainGameInstance）：
  `entity=0x2f736071400 entity_vtable_rva=0x2326128 token=0x01000007`。
- 两次 `pl0000.factory`（tid33232 / tid10688）均 `vtable_ok=1`：
  - 12:54:46.296 call1 → `Pl0000=0x2f796720800`；pm.state call218 起：
    token `0x01012ba1`(index76705) → entity `0x2f7800a4400` behavior `0x2f796bd7000`。
  - 12:55:13.075 call2 → `Pl0000=0x2f78e838800`；pm.state call1615 起：
    token `0x010125a0`(index75168) → entity `0x2f8600b5800` behavior `0x2f78e767400`。
- 两次状态中新增的两个 RVA 相同：
  - `entity_vtable_rva=0x22e1e40`（不是 MainGameInstance 的 0x2326128）
  - `behavior_vtable_rva=0x2322da8`

### 48 帧 backtrace 的增量

第一次 factory 的 backtrace 与 A1.2 相同，没有超过 24 帧的额外模块内返回地址。
第二次（实际触发玩家刷新的那条链）在 `0x1296c03` 之后新增且只新增：

```text
0x1b8d0e7 > 0x1267010 > 0x126aa5f > 0x126c9e9 > 0x102c66b > 0xffffffffffffffff > 0xffffffffffffffff
```

即从 `0x1296ba0` 的 caller 缩小到 **0x1b8d080**（0x1b8d0e2 call 0x1296ba0），再往外
就是与 PM update 相同的通用 callback 调度链 `0x1266f20 -> ...`，之后栈空。48 帧已触底，
不需要再加深；整条 SceneObjectState=5 链是在通用 tick/callback 调度内完成。
`0x1b8d080` 是 0x1b8cfc0 相邻的另一种 handler；进一步上游只剩调度器。

## 2. 实机 vtable 静态追查（关键）

### 2.1 普通 Entity 的 vtable=0x22e1e40，构造器 0x12839d0

- `0x22e1e40` vtable 前两项：`0x141284080`, `0x141283a20`；紧随其后是
  `worldId`, `layerId` 及 `pt::physics::...` 等字段；其 vtable 的引用点只有：
  - `0x12839dd: lea rax,[rip+...] ; mov [rcx],rax`（函数 0x12839d0 的构造器）
  - `0x1283a2a`（另一构造器 0x1283a20）
- `0x12839d0` 只有一个直接 caller：**`0x12da394`**。它属于 **`0x12da350`**：
  - `0x12da371: mov ecx,0x870; call 0xfec6d0`（operator new，0x870 = Entity 对象大小）
  - `0x12da394: call 0x12839d0` 构造（设 vptr=0x22e1e40）
  - 随后初始化 Entity 内部表/组件容器并返回新对象。
- `0x12da350` 的三个返回调用点是：
  - `0x12da4fd`（函数 **0x12da490**）
  - `0x12da1fe`（函数 0x12da1c0）
  - `0x12d4944`（函数 0x12d4920）

### 2.2 真正创建控玩家的 Entity+Pl0000 的候选：0x12da490

工厂创建链上已知 `0x62b9f0` → `0x12da2b0` → **`0x12da490`**：

- `0x12da490` 在 `0x12da4fd` 调用 `0x12da350` 分配一个 0x870 的 Entity 对象；
- 同一个 `0x12da490` 随后在 `0x12da734 call 0x1283c50`（thunk：`add rcx,0x10; jmp 0x1b7f790`）
  → `0x1b7f790` → `0x1b7b780` → `0x1b7b200` → `0x104a430` → `0x6151b0` 创建 Pl0000；
- 该调用点返回地址 `0x12da739` 正是 A1.2/A1.3 factory backtrace 里的其中一帧。
- 之后 `0x12da490` 的返回对象供 `0x62b9f0` 写入 `PM+0x2238` 的 EntityId。

结论（高可信）：**普通场景角色的 Entity 是在 `0x12da490` 里由 `0x12da350` 分配并构造的
（0x870 字节、vtable 0x22e1e40），随后同一调用链创建它的 `Pl0000` 组件**。以前只 Hook
`0x1B54BF0` 看不到它，因为它是另一套构造/初始化路径（并非调用 MainGameInstance 的
24B 槽登记函数）。这不是“又找到另一个孤立地址”，而是已与运行中的 `0x62b9f0` 回调链闭合。

尚未做的：未在运行时 Hook `0x12da350` 验证三次分配/参数；未确认三个 0x12da350 caller
（0x12da490 / 0x12da1c0 / 0x12d4920）分别对应哪种上层语义；未进入任何 spawn 调用。

## 3. 当前进度与下一步

- Stage A 只读观测已成功：14/14 AOB，三个 Hook，运行时后端 vtable/EntityId 全可读。
- 已从“只找到 MainGameInstance 登记核”的歧途，重新定位到**正常角色 Entity 的分配函数
  `0x12da350` 及其 caller `0x12da490`**；计划下一步用只读探针 Hook `0x12da350`，记录其
  caller、参数（rcx/rdx/r8）、返回 Entity 指针/vtable，确认游戏正常游玩时谁在何时创建
  什么 Entity。仍不直接生成，不写对象。
