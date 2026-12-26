# NG4 白金引擎第二角色 · 静态逆向记录 v1

> 2026-12-25。纯离线分析 `.org`：没有启动游戏、没有 VEH/INT3、没有修改内存或文件。
> 目标：为 E0「第二真实角色」找 `FollowNpc` / `Pl0000` / `PlayerManager` 的静态入口证据。
> 地址均为 **RVA**（ImageBase `0x140000000`）或 RVA 指令位置；不是运行地址。

## 1. 输入与基础事实

- 文件：`逆向/原始文件/NINJAGAIDEN4-steam.org`（机器 `0x8664`）。
- `.text`：RVA `0x1000`，raw `0x400`，大小 `0x20bf9dc`。
- `.pdata` 有 106,550 个 RUNTIME_FUNCTION 边界，可查函数 start/end。
- 工具：Python pefile + capstone，扫描 `.text` 的 RIP-relative dword 引用。

## 2. 第一轮字符串与引用结果

| 字符串 | 文件 offset | RVA | 直接引用 |
|---|---:|---:|---|
| `FollowNpc` | 0x214bd78 | 0x214cf78 | `0x4E8FCF` 的 `lea rax,[rip+0x1c63fa2]`，位于函数 `0x4E8F00` 内 |
| `app::FollowNpc` | 0x214bd98 | 0x214cf98 | 未找到 .text 直接 RIP-relative 引用 |
| `app::Pl0000` | 0x20c8c58 | 0x20c9e58 | 未找到直接引用 |
| `Pl0000` | 0x20c8c5d | 0x20c9e5d | 未找到直接引用 |
| `Pl0000Impl::updatePhotoMode` | 0x2155e18 | 0x2157018 | `0x5711B6` 附近 `lea r9,[rip+...]`（lambda/type-name 字符串用法） |
| `PlayerManager::update` | 0x216f0ed | 0x21702ed | 未找到直接引用 |
| `PlayerManager::update`（第2处） | 0x239aad8 | 0x239bcd8 | 未找到直接引用 |
| `BehaviorAppBase` | 0x20c8b4d | 0x20c9d4d | 未找到直接引用 |

注：只扫了 .text 的 RIP-relative dword。没有直接引用不代表类/函数不存在，可能是通过
std::string/反射表/回调表使用。

## 3. `0x4E8F00` 是什么

`.pdata` 给出函数 `0x4E8F00`（约 0x1FD 字节）。反汇编可见它：

- 多次 `lea` 取字符串常量（包括 `FollowNpc` 和 `app::FollowNpc`）；
- 同一函数还引用了 `Npc`（0x20C98C0）、`Category`（0x20CAFD8）、`Name`（0x20CBAEC）三个短字符串；
- 构造两个长度分别为 9 和 15 的栈上字符串（little string 结构）；
- 调用 `0x141048D80`、`0x141048C00`、`0x141045E80` 等非平凡 helper；
- 最后释放字符串临时对象并返回到 `0x4E90FC`。

这更像**类型名/反射登记代码**，而不是 `FollowNpc` 的方法或生成函数，不能拿它当第二角色入口。
函数起点的直接 `call` 也尚未找到（可能被初始化表/指针表间接引用），下一步应从它的数据引用或
反射系统注册结构反查。

## 4. 目前能说与不能说

### 能说的

- NG4 二进制里有与 NieR 同族白金引擎的类型名：`app::Pl0000`、`app::Pl0000Impl`、
  `BehaviorAppBase`、`EntityList`、`PlayerManager`、`FollowNpc`。
- `FollowNpc` 的名字确实进入了某种类型/反射登记流程（`0x4E8F00`）。
- 没有找到标准 MSVC RTTI 类描述符 `.?AVFollowNpc@...` / `.?AVPl0000@...`（现有线索为
  lambda 类型名与普通类型名，不能用常规 `RTTI COL → vtable` 一步拿到虚表）。

### 还不能说的

- 还不能说 `FollowNpc` 继承 `Pl0000`、能战斗、有玩家控制器；也还没有它的生成函数或 vtable。
- `PlayerManager::update` 目前只是字符串，未定位到其函数 RVA；不可凭名字猜地址。
- 没有任何地址达到“可装 Hook”的证据等级。

## 5. 下一步静态路线

1. 对 `0x4E8F00` 做完整反编译，确认它注册了什么类型对象、写入哪个全局表。
2. 查它的指针/初始化器引用（callers 扫描为 0），找其数据表/构造函数；再找 `FollowNpc` 类型描述符。
3. 沿 `FollowNpcImpl::updatePhotoMode` 的 lambda 签名/异常处理元数据找 `FollowNpcImpl` 的代码边界。
4. 找 `NpcSpawnerComponent`/`NpcSpawnerRouteModule` 的注册或真调用，确认序章濑织是否就是 `FollowNpc`。
5. 只有得到可验证的函数入口、caller 和原字节后，才设计 AOB 签名与正常 detour。

## 6. 第二轮：类型注册链与全局表（2026-12-25 续）

### 6.1 结点表 → 链表头 → 初始化时遍历

- `0x4E8F00` 的 qword 指针只在 RVA `0x269B430` 出现。
- `0x269B430` 所在区段是 `{函数指针, 0}` 的 16 字节步长数组：`0x269B420→0x310500`,
  `0x269B430→0x4E8F00`, `0x269B440→0x4F8D40`……。
- RVA `0x63D0` 是 thunk：`lea rcx,[rip+0x2695059]`（得到 `0x269B430`）→ `jmp 0x141049F00`。
  `0x1049F00` 实际只做：
  `rax = [0x295D210]; [rcx+8]=rax; [0x295D210]=rcx; ret` → 把该结点头插进链表。
- `0x1049EF0` 是 `return [0x295D210]`。
- 在 0x1038050–0x1039FBA 初始化函数的 `0x1039C72`：
  `call 0x1049EF0` → `rbx=head`；`loop: call qword ptr [rbx]; rbx=[rbx+8]; jne loop`。
- 即：**初始化函数 0x1038050 构造完类型数据库后，遍历 0x295D210 链表并逐个调用注册回调**，
  其中一个回调就是 `0x4E8F00`。`0x63D0` thunk 的插入动作由静态初始化代码调用；这是注册回调的调用链。

### 6.2 注册上下文全局指针与初始化调用链

- `0x4E8F00` 里 `0x1048AF0` 先读 `rcx=[0x295D208]` 并调用 `0x10458F0`，由后者写这个上下文的多张表。
- `0x295D208` 唯一写入点：`0x1038206` 的 `mov qword ptr [rip+0x1924ffb], rsi`；
  所在函数 `0x1038050`，由 `0x104B3C0`（RVA `0x104B3FA` 处 `call 0x1038050`）调用；
  `0x104B3C0` 只被 `0x10251F0` 调用（call site `0x1025CA1`）。
- `0x104B3C0` 的字符串里出现 `le::InitializationSettings`（0x2262880 附近，前后有非文本字节）；
  `0x10251F0` 在 `0x10251F0–0x1025CE4`，2804 字节，是更上层的初始化器。
- **重要修正：** `0x295D208` 指向的是 `0x104B3C0` 栈上的临时对象（`rsp+0x20`），
  该函数返回前会在 `0x104B42A` 对 `rsp+0x198` 调析构，在 `0x104B435` 调用 0x104B110
  （看起来是 0x1038050 所构造对象的析构/清理）。因此它更像**初始化期上下文指针**，
  不能直接宣称是“持久类型注册表”。它附近的 `0x295D210` 是链表头，两者在同一块全局 BSS。

### 6.3 0x4E8F00 注册的 FollowNpc 记录（强证据）

`0x4E8F00` 的字符串参数依次为：

- 0x20C98C0 `Npc`
- 0x20CAFD8 `Category`
- 0x214CF78 `FollowNpc`
- 0x20CBAEC `Name`
- 0x214CF90 起 16 字节 GUID `EEA5D33BE5DEC994` 后接 `app::FollowNpc`

它通过 `0x1048D80`（两次）写入属性，通过 `0x1048C00` 传入
`0x20FF240` 的 GUID `BD6F41D7781AF528` + `app::BehaviorSimpleActionBase`，看起来是设置基类。
`0x1048AF0` 还接收若干代码指针（0x4E8A90、0x4E8D40、0x4E9100、0x8F430……），
并由 0x1048AF0 的记录填充到新对象 +0x18 起等字段。结论：**FollowNpc 是记录
“Category=Npc, Name=FollowNpc, 基类 BehaviorSimpleActionBase”的类型元数据**，且该记录
的父类指向 BehaviorSimpleActionBase。

### 6.4 仍未完成的部分（不能吹成确认）

- FollowNpc 的 vtable、构造/析构、实际 update 入口、生成函数：尚未确认。
- Pl0000 / Pl0000Impl 的构造、生成、注册 EntityList 的路径：尚未确认。
- PlayerManager::update：字符串已有，但函数 RVA、调用者、受控角色选择逻辑仍未确认。
- 已确认的只是注册/初始化骨架与元数据关系，**仍没有可直接安装 Hook 的地址与签名**；
  下一步要沿 0x10458F0 的数据结构（+0x40 / +0xD0 / +0x110 / +0x120）、
  FollowNpc 元数据里的回调指针、`FollowNpcImpl::updatePhotoMode` 的引用与 `.pdata` 继续挖。

### 6.5 后续检查（同轮）

- `0x104B110` 确实是容器清理：它遍历并释放 `+0x110/+0x120/+0xD0` 等 map/vector 的节点，
  进一步支持 `0x295D208` 指向的是 `0x104B3C0` 临时上下文而非持久数据库。
- `0x104B3C0` 在 0x104B40B 调用的 `0x105AC30` 会 `new(0x108)` 一个对象并调用 `0x105AC90` 构造；
  0x105AC71 写入全局 `0x295D248` 指向该对象（0x104B3C0 栈上 `rsp+0x198` 槽位）。
  0x105AC90 开头比较的是来自 `rdx+0x78..0x80` 一批字符串与 `0x120A119` 常量（与该
  `le::InitializationSettings` 相关）。这条线看来偏向初始化设置管理器，没找到类型元数据表。
- 所以目前可给的可执行结论仅到：**初始化回调链、链表头 0x295D210、上下文 0x295D208、
  FollowNpc 元数据注册函数 0x4E8F00**。还没翻到持久的类型→工厂/vtable 映射，不能把
  0x295D208 或 0x295D248 当注册表基址写 Hook。

## 7. 第三轮：FollowNpc / FollowNpcImpl vtable、构造、工厂落位（2026-12-25 续）

### 7.1 `FollowNpc` 包装对象（0x120 字节）与 vtable `0x214CEA8`

- 对 `0x4E8F00` 注册时传入的 `0x8FB90/0x8F6A0/0x8F440/0x4E9100/0x4E8D40/0x4E8A90/0x8F430` 继续核对；
  同时 `0x4E8F00` 在 `0x4E9052` 用 `lea rdx, 0x4E8BD0`、`0x1045E80` 生成一个回调包装，
  并在 `0x4E90EF` 调用 `0x1048C10` 把它追加到注册 builder 的 `+0x50` 向量。
- **`0x4E8BD0` 是 `FollowNpc` 的 0x120 字节对象构造/工厂函数候选（强证据）**：
  - `0x4E8BEA: mov ecx,0x120` → `0xFEC6D0` 分配（operator new）。
  - `0x4E8C04..0x4E8C09: rcx=obj, rdx=0; call 0x385000` 调基类构造。
  - `0x4E8C0F..0x4E8C1A` 清 `+0x110/+0x118`（shared_ptr 空态）；`0x4E8C25` 取
    `0x214CEA8`，`0x4E8C2C: mov [rbx],rax` 写 vptr，`0x4E8BF4/0x4E8C59` 保存该对象。
  - `0x4E8C37..0x4E8C42` 调 `0x4E88E0` 生成 shared_ptr 控制块，再调 `0x21E1D0`
    拷入对象 `+0x110/+0x118`；因此包装对象在 `+0x110` 持有另一对象。
- **`FollowNpc` vtable 候选 = `0x214CEA8`，共 26 个 qword 槽（`0x214CEA8..0x214CF70`）**；
  `0x214CF78` 起就是字符串 `FollowNpc`。全 .text 的 RIP-relative xref 仅 3 处，
  均在上述对象生命周期代码：`0x4E897F`（析构恢复 vptr）、`0x4E8ADF`（副本数组构造）、
  `0x4E8C25`（工厂构造）。无其他类引用该表。
  - slot `+0x00` → `0x4E93F0`：`lea rax,[rip+…]; mov [rdx],rax; ret`，返回
    `0x214CF90`（GUID `EEA5D33BE5DEC994` + `app::FollowNpc`）——类型标识 getter。
  - slot `+0x08` → `0x4E8A50`：deleting destructor（先 `call 0x4E8970`，
    若 `dl&1` 再以 `edx=0x120` 调 `0x1F12BC8` 释放）。
  - 若干槽（如 `+0x28→0x911F0`、`+0x30→0x90580`、`+0x40→0x917B0`）转去
    `[this+0x28]` 的虚表，可证这是带内嵌/外部实现对象的外层类，不是 RTTI 描述符。
- 配套析构：`0x4E8970` 是 non-deleting destructor（恢复 vptr `0x214CEA8`、释放
  `+0x110/+0x118` 的 shared_ptr、最后 `jmp 0x385070`）；`0x4E8A20` 是另一个已有
  vtable `0x214D098` 的 deleting 控制块析构，不与 `0x214CEA8` 混。

### 7.2 `FollowNpcImpl`（0xA80 字节）构造、vtable `0x214D0B8`、方法槽

- `0x4E88E0` 在 `0x4E88FA` 以 `ecx=0xA90` 分配控制块；`0x4E8919..0x4E892E` 写
  `+8/+0xC=1` 与引用计数 vtable `0x214D098`；`0x4E8931..0x4E8938` 以
  `rcx=ctrl+0x10, rdx=FollowNpc*` 调 **`0x4E9400`**。它返回 `{ptr=ctrl+0x10, ctrl=ctrl}`
  的 shared_ptr 二元组。因此在 `0x4E8BD0` 中，包装对象的 `+0x110/+0x118` 指向
  这个「控制块 + 0xA80 对象」。
- **`0x4E9400` = `FollowNpcImpl` 构造（强证据）**，对象基址 `ctrl+0x10`（有效 0xA80 字节），
  返回后由 `0x4E88E0` 的 shared_ptr 持有；构造被传入 `FollowNpc*` 并写入
  `[impl+0x820]=wrapper`（`0x4E9427`）。
  - `0x4E9417: call 0x385B70` 基类构造。
  - **`0x4E941D..0x4E9424` 写 vptr `0x214D0B8`**（`lea rax,[0x214D0B8]; mov [rdi],rax`）。
  - 随后清/构造 `+0x828`、`+0x858..0x868`、`+0x888` 的嵌入对象（vptr `0x20D8B68` 等）、
    `+0x900`、`+0x978`、`+0x9F0`、`+0xA68`，`+0xA70=0`、`+0xA74=1.0f`。
- **`FollowNpcImpl` vtable = `0x214D0B8`，到 `0x214D390` 为止共 92 个槽**
  （`92*8=0x2E0`，紧接着 `0x214D398` 字符串 `pl2200_Face_CS`；全部 92 个槽指向 .text）。
  构造设置点 `0x4E941D`、析构恢复点 `0x4E962D` 两处 xref 均引此表；析构代码直接
  `call [rax+0x2D0]`（槽 90）= `0x2897A0`，也验证 92 槽表的范围。
  - slot `+0x00` → **`0x4E97D0`**：deleting destructor（`call 0x4E9620`，若 `dl&1`
    以 `edx=0xA80` 调 `0x1F12BC8`）。
  - **non-deleting destructor = `0x4E9620`**：重新写 vptr `0x214D0B8`，释放
    `+0xA68`、`+0x9F0/+0x978/+0x900/+0x888` 嵌入对象，释放 `+0x828` 所指，最后
    `jmp 0x385BB0`。
  - slot `+0x10` → **`0x4EA2C0`**：函数内 `0x4EA7AF: lea r9,[0x214D3A8]` 取到
    `"FollowNpcImpl::updatePhotoMode"`，随后 `0x128EB90` 建立计时/跟踪 scope 并存入
    `[rdi+0xA68]`，`0x4EA7FE` 以 `dl=1` 调 `0x125F510`。**`0x4EA2C0` 即
    `FollowNpcImpl::updatePhotoMode`，是 vtable 槽 `+0x10` 的强证据**（不是构造）。
  - slot `+0x78` → `0xA03E0`：函数内依次引用 `"BehaviorImpl::actorUpdate"`（+0x290）、
    `"BehaviorImpl::actorAfterAnimation"`（+0x298）、`"BehaviorImpl::actorPostUpdate"`
    （+0x2A0）三个 scope 名称；属于 Behavior 生命周期候选，**尚不能仅凭字符串把
    0xA03E0 当每帧 update**，需要继续追调用/虚表/字段。
  - 其余明确槽（节选）：`+0x48→0xA3CC0`（内部 `BehaviorImpl::actuallyReleaseEntity`），
    `+0x298→0x4E9C10`、`+0x2A0→0x4E9AB0`（距目标阈值/`pl2200_idle_lp`）、
    `+0x2A8→0x4E9B80`、`+0x2B0→0x4E9810`（`pl2200_walk_st`/`pl2200_walk_lp`）。
  - 完整 92 槽清单已落盘：
    `研究/静态逆向/output/follow_npc_impl_vtable.txt`（工具/索引同样在 `研究/静态逆向/tools`）。

### 7.3 现阶段可信度与未清零

- **强（已可写账本，尚未达到 Hook 安装）**：`0x214CEA8`→FollowNpc vtable；
  `0x4E8BD0`→FollowNpc 工厂/构造；`0x214D0B8`→FollowNpcImpl vtable；
  `0x4E9400`→Impl 构造；`0x4E97D0`/`0x4E9620`→析构；`0x4EA2C0`→updatePhotoMode。
- 仍须确认：FollowNpcImpl **每帧 update 真实 RVA 与调用约定/调用者**、生成入口、
  PlayerManager::update、Pl0000/Impl 构造/生成/EntityList 注册、AOB 原字节与 Hook 候选。
  目前这些只是静态候选，不是已安装 Hook；未启动游戏、未用探针、未改内存或二进制。

## 8. 第四轮：Pl0000 / Pl0000Impl、update 槽与 PlayerManager::update（2026-12-25 续）

### 8.1 `.pdata` 修正：必须合并 CHAININFO 片段

- 直接解析 106,550 条 RUNTIME_FUNCTION 会把被 MSVC 拆成 CHAININFO 的大函数截断。
  例：`0x4EA850..0x4EA869` 仅是首片，`0x4EA869` 起多个片段的 UNWIND_INFO flags=4，
  chain 的 BeginAddress 均指回 `0x4EA850`，完整函数体到 `0x4EAC75`。
  工具 `研究/静态逆向/tools/ng4re.py` 已按 chain 的根 BeginAddress 合并 span；本报告
  所有 `func_at`/完整函数大小均为合并后的结果。这不是对原始二进制做修改。

### 8.2 `Pl0000` 外层对象、`Pl0000Impl` 及构造/工厂（强证据）

- `0x617210` 是 `Pl0000` 的**元数据登记辅助**（被 `0x615727` 直接调用）：
  写 `Category=Behavior`、`Name=Pl0000`，builder 基类 GUID `0x20C9D40` =
  `app::BehaviorAppBase`；工厂 `0x6151B0` 经 `0x1045E80` 包装后追加到 builder+0x50，
  属性/方案回调为 `0x6152F0` 等。
- 顶层注册回调候选 **`0x6156B0`** 调 `0x1048AF0`（参数为 GUID 记录 `0x20C9E50`，
  GUID `72A90AE379CF9BD5` + `app::Pl0000`、`0x20C9E50` 即 `0x6171B0` 返回的类型标识）。
  该回调指针在静态登记表 `0x2697C60` 中，和 FollowNpc 的 0x269B430 同类。
- 单实例工厂 **`0x6151B0`**：`0x6151CA: ecx=0x760 → 0xFEC6D0` 分配；以
  `rcx=obj, dl=1` 调 **`0x614C50`**；再设 vptr `0x216E688`；随后造一个 16B 持有块
  （vptr `0x20CB7D0`、含 Pl0000*）并把「类型信息（0x30B）+ 持有块指针（+0x30）」
  的 0x38B 结果写入调用方。**生成/克隆入口点：单实例 `0x6151B0`**。
  另有数组工厂 `0x6150B0`（分配 `count*0x760`、逐项 dl=1 构造并加数组持有块）。
- **`Pl0000` wrapper：0x760 字节，vtable `0x216E688`（26 槽），构造 `0x614C50`**。
  - `0x614C69: call 0x91AB0` 调 `BehaviorSimpleActionBase` 基类构造；
    `0x614C6F..0x614C76` 写 vptr `0x216E688`；`+0x100=0, +0x108=0`；
    初始化 `+0x110` shared_ptr 等字段。
  - 当 `dl=1`（工厂路径）时：`0x614D4B: ecx=0xC650` 分配 make_shared 控制块，
    `0x614D85..0x614D8C` 以 `rcx=ctrl+0x10, rdx=wrapper` 调 **`0x565520`**；
    `0x614DB1..0x614DCA` 引用计数+1 后把 `{ptr=ctrl+0x10, ctrl}` 存放于栈并先把
    该对传给 `0x93B70`，随后 `0x614DF0..0x614E03` 明确写
    **wrapper+0x100 = ptr、wrapper+0x108 = ctrl**。所以 **Pl0000 wrapper 的
    shared_ptr<Pl0000Impl> 在 +0x100/+0x108**（不是 FollowNpc 的 +0x110/+0x118）；
    wrapper 的 `0x617E80/0x617E40` 等直接读 `[this+0x100]`→`Pl0000Impl` 字段。
  - vtable `0x216E688` 26 槽：slot0=`0x6171B0`（返回 GUID 记录 `0x20C9E50`），
    slot1=`0x615070`（deleting destructor），与 FollowNpc wrapper 的 `0x214CEA8`
    同形；直接 xref 到 `0x216E688` 的仅构造/析构/数组工厂/单实例工厂 4 处。
- **`Pl0000Impl`：0xC640 字节（控制块 0xC650，对象在 ctrl+0x10），
  vtable `0x2156D80` 共 83 槽，构造 `0x565520`**：
  - 构造 `0x565520`：`call 0x965D0`（BehaviorImpl 基底构造）、
    `0x56554F..0x565556` 写 vptr `0x2156D80`，随后构造大量子对象/字段
    （含 `0xC370` 等）；`0x567FD0` 是该类 deleting destructor（先 call `0x566D70`，
    再以 `edx=0xC640` 调 0x1F12BC8 释放）；`0x566D70` 为 non-deleting destructor。
  - `Pl0000Impl` vtable 终点 = `0x2157018`（紧接字符串 `Pl0000Impl::updatePhotoMode`）。
  - **slot `+0x10` → `0x5707D0` = `Pl0000Impl::updatePhotoMode`**（强）：
    函数体 `0x5707D0..0x5713E9`，`0x5711B6: lea r9,[0x2157018]` 取该字面名，
    随后走 scope 登记。
  - **slot `+0x30` → `0x571E50` = `Pl0000Impl` 的 update 覆盖（强）**：
    函数 `0x571E50..0x5738DE`（0x1A8E B），`rcx=this` 单参；开头
    `call 0xA1C00`→复制坐标到 `+0x12C0`，`0x571EE8: call 0x9EFC0` 调公共基类 tick，
    随后大量状态/输入/动作更新；它是 `rcx=this` 的 ordinary Win64
    `__fastcall(void* this)`，函数尾通过多条路径返回。与 FollowNpcImpl 的 slot
    `+0x30` 同索引（同属 BehaviorImpl 风格派生族）。把 `+0x30` 称为 update 的
    直接证据是虚表槽一致 + 调用公共 tick + 整帧状态处理；未见独立字符串字面
    "Pl0000Impl::update"，故该方法名标为**强语义/高可信候选**，不是字面符号证明。

### 8.3 `PlayerManager` 主体、注册的 update 回调（强）

- `0x625B80` 是包含 0x2600 字节内层对象的 wrapper：`0x625BBB: ecx=0x2600` 分配，
  `0x625BDB: call 0x6268F0`；`0x6268F0` 大小 0xB3B，初始化内层对象全部字段
  （`+0x20..+0x22`、`+0x2238`、`+0x2248`、`+0x25E8` 等，并填 `+0x1358` 等）。
  因此 `0x6268F0` 是 PlayerManager 主体构造/初始化（**强**）。
- **`0x62BE30` 是安装 update 任务的初始化函数**：它构造捕获 `this(rdi)` 的
  callable（函数指针 `0x62D460`，在 `0x62C09F` 取得），然后
  `0x62C102..0x62C119: rdx=this+0x120, r8=0x21702E8 "app::PlayerManager::update",
  rcx=调度器对象, r9=&callable → call 0x125F6D0`。0x125F6D0 → 0x1266780 →
  0x1269120/0x1268D90 把任务挂入执行器（动态调用，故静态没有直接 `call 0x62D460`）。
- **`PlayerManager::update` 的已注册回调函数体 = `0x62D460..0x62D8B7`（0x457 B）**。
  - 进入后可读字段：`[rcx+0x20]` 生效标志、`[+0x14BC]` 运行态、`[+0x14A0]`/`+0x14B0`；
    先把 `+0x21` 清 0；末尾 `0x62D8B2: jmp 0x62D8C0` 收尾。
  - 前半处理 `[+0x14BC]==6` 的附加运动/相机位移（读 `+0x25E8`），读取/传递位置和循环态；
    中段从 `[+0x2238]` 解出受控 `Pl0000*`，按 `+0x14BC` 的 1–5 分支派发；
    后段处理 `+0x237C/+0x237D/+0x2380/+0x2388..238F` 和 0x629610/0x62A420 的待生效切换；
    最后 `0x62D8A5 call 0x62DC10` 调后续更新。
  - 调用约定 **Win64 MS x64，`rcx = PlayerManager*`、单 this 参数；返回 void**；
    作为调度 callable 调用时，仍以 rcx 接收捕获的 this。不是 `__stdcall` 32-bit 等。
  - **直接静态调用者为空**；静态调用链为：初始化 `0x62BE30` 注册
    `name="app::PlayerManager::update"` 的 callable（`0x62D460`），以后由引擎任务调度器
    通过该 callable 调用。这是调用者证据的准确边界，不能写成某处 `call 62D460`。

### 8.4 PlayerManager 中“受控角色”的选择/解析逻辑

1. **主句柄**：`PlayerManager+0x2238` 是 16 字节弱引用（qword 表指针 +
   dword token）；`+0x2248` 是第二个同形句柄。`update` 在 `0x62D4E0`/`0x62D4EF`
   用 `0x84840(&[+0x2238], 0)` 解出组件，再 `0x84BB0(ptr)` 判类；
   若成功则受控角色就是此 `Pl0000*`，把 `[+0x14A0..14BC]` 位置/朝向/状态传给
   `0x618EB0`。在 `0x62D57C`/`0x62D58E` 又用 `0xF16FF0(&[+0x2238], 0)` 后
   `0x84BB0` 得到同一类对象，按 `[+0x14BC]` 的 1..5 调 `0x618DD0/0x619180/0x618DB0/0x619160/0x618E90`
   （分别 tail 到 `0x5FFFD0/0x600190/0x5FFBE0/0x600160/0x600130`，这些又调
   `Pl0000Impl` vtable `+0x98`=0x5F55C0，参数分别命令 0x26/0x28/0x08/0x20/0x10）。
2. **EntityId 解析**：`0x1272880(&id)` 取 `[id]` 作表对象，`0x1B54F50` 取
   `[id+8]` token：`index = token & 0xFFFFFF`、`gen = token >> 24`；表
   **begin=[table+0x10], end=[table+0x18]，槽 24 字节**；检查
   `slot+0x12 != 0` 且 `word[slot+0x10]==gen`，成功后返回 `qword[slot]`（实体指针）。
3. **后处理**：合法 `Pl0000*` 在 `0x618EB0`（有可空 impl 指针时）调用 `0x56FAE0`；
   同一 `Pl0000` 还在 `0x62D508..0x62D549` 收到 update 传来的 `v3 +[+0x14A0]`。
   随后 `0x84840` 链把 `pt::engine::game::BehaviorComponent`（GUID 记录 0x20C9C30）
   传给 `0x84BB0`，后者通过类型描述运行期比较 `app::Pl0000`（记录 0x20C9E50）；
   这是 **把 BehaviorComponent 精确定位成 Pl0000 的选择/过滤点**，不是 RTTI 类名查找。
4. **句柄写入者**：`0x62B8A0` 通过 `0x12BF190` 在 `[PM+0x38]` 订阅闭包
   `0x62B9F0`；`0x62B9F0` 先 `0xF17EA0(PM)` 得上下文，再由
   `0x12DA2B0(ctx,&[PM+0x38])` 取对象 r15，随后把 `0x1283EB0(r15)` 返回的
   EntityId（r15+0xc0 的 `{qword,dword}`）拷到 `[PM+0x2238]/[PM+0x2240]`，
   并注册后续回调 `0x62B0E0`。0x62C370 在 `0x62CBBA` 调 `0x62B8A0`，
   因此重新选人/绑定走 `0x62D130 → 0x62C370 → 0x62B8A0 → 0x62B9F0`；
   `0x62D130` 还由 `0x626799`、`0x62952A` 等“句柄失效则重建”的路径调用过。
5. **角色类型与外观**：
   - `0x628900` 在当前映射里按 key 找到字符串，取末 3 字符比较 `'YKM'`/`'RYU'`，
     返回 0/1；`0x62D32A` 写入 `[PM+0x2268]`，`0x62C402` 复制到 `[PM+0x2264]`。
     该字段在 `0x629610`/`0x62A420`/`0x62C160`/`0x62B0E0` 用作模型/服装分支。
   - `0x629610(rcx=PM*, edx=idx 0..3, r8b=force)` 比较/更新 `[PM+0x380]`，
     按 idx/角色类型选 `NewPlayer_*`、`Player_Ryu_*`、`Syuriken_*` 模型资源；
     入口还对 `+0x2264`（0/1）及“正在切角色”门 (`+0x2384/+0x2385`) 做分支，
     并把待处理切换写到 `+0x2388/+0x2389/..`。`update` 在 `0x62D7CB..0x62D894`
     消费这些字节并回调 `0x629610`/`0x62A420`。这部分是**角色类型/模型外观选择**；
     受控实体本身的筛选仍是前述 EntityId → BehaviorComponent → `app::Pl0000`。
   - `0x62C370` 还会清 `+0x2238`（0xB6DAA0）并按 `+0x2264/+0x2268` 重建模型；
     它是受控角色重绑定的汇集点。

### 8.5 生成 / EntityList 等价物：已证与未证边界

- 目前未找到名为 `EntityList` 的类/全局/方法符号；`.rdata` 的 6 个 `"EntityList"`
  全是组件属性名（GroupEntityList/TargetMeshEntityList/BezierEntityList/
  ReflectionCaptureControlAreaComponent EntityList/HolderEntityList/TargetEntityList），
  唯一 xref 是 ReflectionCaptureControlAreaComponent 元数据里的字段名，不是玩家/实体管理器。
- 已证实的等价链路是：`BehaviorComponent*` 只能通过 **EntityId 槽表** 解析出来
  （`0x1272880→0x1B54F50`，24 字节槽、active +0x12、generation +0x10；
  `[EntityId]=table`，`dword[EntityId+8]=token`；`0x1282840/0x1283CF0`
  再用 `entity+0x178` 的组件查表按 GUID 取 `BehaviorComponent`；`0x84BB0`
  用运行期类型链确认是 `app::Pl0000`）。
- **续查结果（见 8.7）**：24B 槽表登记函数已找到：`0x1B54BF0`。Pl0000 工厂
  返回后由哪个具体实体创建者把它挂到哪个 `Entity` 上仍未证；工厂不直接写槽表。

### 8.6 类型工厂的通用调用器与可执行生成链

- `0x104A430` 是**工厂回调通用调用器**：它读 `global 0x295D208`，用传入的
  type key（`[rcx]` dword、`[rcx+8]` qword）调 `0x1044830` 得 builder；
  遍历 `builder+0x50..+0x58` 的 callback 指针数组，对每项用 `0x10484D0` 过滤，
  命中后 `0x10484B0(callback, rdx=out, r8=arg)` 调用 callback 的 `[+0x18]`
  函数指针（`0x10484B0` 实测：`rcx=out, rdx=arg` 后 `call [callback+0x18]`）。
- `0x6151B0` 正是由 `0x6172DC: lea rdx,[0x6151B0]; call 0x1045E80` 包装成
  “capture 24B + 函数指针 at +0x18”的 0x20B callback，再经 `0x1048C10` 写入
  builder `+0x50`。所以：
  `0x104A430(type key) → builder+0x50 callback → 0x6151B0 → 0x614C50(dl=1)
  → 0x565520 (Pl0000Impl) → 0x614DD8 0x93B70 挂 wrapper+0x28/+0x30 和
  +0xC8/+0xD0；+0x100/+0x108 保存 Impl 指针/ctrl → 返回 0x38B typed holder`。
  其中 0x93B70 也解释了 wrapper vtable 中所有 `mov rcx,[rcx+0x28]` 转发槽的来源。
- **静态可确定**：`Pl0000` 的生成入口是上述工厂链；工厂返回的 0x38B holder 的
  `+0x30` 是 vtable `0x20CB7D0` 的 0x10B 持有块，`[+8]` 是 Pl0000*；+0x00..+0x2F
  是 `0x104B090` 拷贝的类型描述。**工厂本身不写 EntityId 槽表**（其函数体中没有
  24B 槽的 active/generation 写入），所以“实体槽入列”发生在此工厂之后的调用者，
  并非构造器自动注册；这条 tail 的静态直接 xref 被类型擦除 callback 切断。
- 可给出**生成端到实体绑定层的静态接口**：`0x104A430`（通用工厂 invoke）、
  `0x6151B0`（Pl0000 单实例工厂）、`0x614C50`/`0x565520`（两级构造）。
  最后一步“返回 holder → 写哪一条 EntityId 槽”仍是**动态调用者的未证域**；
  没有原始字节、没有静态 call-sites，故不写 AOB/Hook。

### 8.7 实体槽登记函数 `0x1B54BF0` 与 EntityId 的来源（强）

- **`0x1B54BF0` 是向 24B 槽表登记实体的函数**（`rcx=store/表对象, rdx=新实体指针,
  r8=[store+0xC8], r9=[store+0xD0]`；后半会回调新对象虚表 `+0x28`）：
  - `0x1B54C27/0x1B54C34` 从 `[store+0x30]` 空闲链取槽，空则按
    `[store+0x18]-[store+0x10] / 24` 的容量增长、调 `0x6AA530` 扩容；
  - 槽有效字节 `[slot+0x12]=1`、generation 字 `[slot+0x10]` 循环 +1（0 跳 1）；
  - `0x1B54D11..0x1B54D47`：`index = (slot - [store+0x10]) / 24`，写
    `dword[newEntity+0x260]` 的 24 位 index 和 `byte[+0x263]` 的 generation；
  - **`0x1B54D54: [newEntity+0x258]=store`**，即新实体的 EntityId 位于
    **`entity+0x258`**：qword0=store，dword2(token)@+0x260；`0x1B54D51` 把
    `newEntity*` 写入 `qword[slot]`；`0x1B54D4D` `inc [store+0x28]` 计数。
  - 这正好匹配 `0x1272880`/`0x1B54F50`：`[id]`=store，`dword[id+8]`=token，
    低 24 位 index、高 8 位 gen，成功返回 `qword[slot]`。**解析与登记闭合**。
- 调用入口链：`0x1B54BF0` 只被 `0x1CF49F0` 的尾跳 `jmp` 调用；`0x1CF49F0`
  （不在 `.pdata` 的 leaf thunk）先 `r9=[entity+0xD0], r8=[entity+0xC8]` 再尾跳；
  它由 `0x14BEE00: mov rcx,[rcx]; jmp 0x1CF49F0` 转向。`0x14BEE00` 的唯一
  直接 caller 是 **`0x126F6A0`**（`0x126F6E7`）：`0x126F6A0` 分配 0x530B 对象、
  `0x1600010` 构造（写 vtable `0x2326128`，GUID 记录 `0x2326180` 名称
  `pt::engine::game::MainGameInstance`）、再经 `0x1B54BF0` 登记并返回该实体。
  它从全局 `0x29A92F8` 取外层持有者，`[持有者]` 为 store；`0x14BED80` 是其设置函数，
  `0x14BEDA0` 析构清全局（0x1D8 holder）。
- 这条链证明 `EntityId -> Entity*` 的写入规则，并把“登记” RVA 钉在 `0x1B54BF0`。
  **仍缺 Pl0000 特定创建者**：`0x6151B0` 返回的是 BehaviorComponent/行为包，不直接拥有
  +0x258 EntityId；须由某个 `Entity` 创建者把此 BehaviorComponent 挂入
  `entity+0x178` 组件表，那个具体创建者没有出现在静态直接 xref 中。

补充 AOB（对 `.org .text` 唯一）：

```text
Entity slot register (core)   RVA 0x1B54BF0  长39B
48 89 5C 24 18 55 56 57 41 56 41 57 48 83 EC 50 49 8B E9 4D 8B F0 48 8B FA 48 8B F1 48 8B D1 48 8D 8C 24 80 00 00 00

Entity register thunk         RVA 0x1CF49F0  长32B
4C 8B 89 D0 00 00 00 4C 8B 81 C8 00 00 00 E9 ?? ?? ?? ?? CC CC CC CC CC CC CC CC CC CC CC CC CC
```

`0x1B54BF0`: MS x64，rcx=store，rdx=newEntity*，r8/r9=store 的回调指针，void/成功 continuation；
vtable 0x2326128/GUID 仅证明有一个使用该模板的具体创建者是 MainGameInstance，不能把它当成
Pl0000 专用工厂。登记入口可作为将来只读观测槽位的新增点，但不在当前未经验证的 E0 Hook 清单里。

## 9. 第五轮：可扫描 AOB 候选（全部已对 `.org .text` 唯一性验证）

> 扫描基线：`NINJAGAIDEN4-steam.org`，ImageBase 0x140000000，
> `.text` RVA 0x1000 大小 0x20BF9DC；`??` 只用于可重定位的 rel32/RIP 位移或
> 可能随版本改动的短分支。模式均为**从函数起始字节开始**，在 raw .text 中
> `match_count==1` 且唯一命中等于所列 RVA。结果机器可读：
> `研究/静态逆向/output/aob_candidates.json`；复核：`tools/aob_verify.py`。

| 目标/角色 | RVA | AOB（`.org`，??=wildcard） | 长度 | 调用约定 | 证据/可信度 |
|---|---:|---|---:|---|---|
| FollowNpcImpl::update 入口 | 0x4EA830 | `40 53 48 83 EC 20 48 8B D9 E8 ?? ?? ?? ?? 48 8B CB 48 83 C4 20 5B E9 ?? ?? ?? ?? CC CC CC CC CC 40 56 48 81 EC 00 01 00 00` | 41 | Win64 MS x64 thiscall，rcx=FollowNpcImpl*，void | vtable 0x214D0B8[+0x30]，调 0x385C60→尾跳完整体 0x4EA850；强语义/高可信候选 |
| FollowNpcImpl::updatePhotoMode | 0x4EA2C0 | `48 89 5C 24 10 48 89 74 24 18 55 57 41 54 41 56 41 57 48 8D 6C 24 C9 48 81 EC E0 00 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 45 2F 48 8B F9 45 33 FF` | 50 | rcx=this（+改回 void） | vtable[+0x10]，函数内自引 0x214D3A8；强 |
| FollowNpcImpl 构造 | 0x4E9400 | `48 89 5C 24 18 48 89 4C 24 08 55 56 57 48 83 EC 20 48 8B DA 48 8B F9 E8 ?? ?? ?? ?? 90 48 8D 05 ?? ?? ?? ?? 48 89 07 48 89 9F 20 08 00 00 33 F6 48 89 B7 28 08 00 00 48 89 B7 58 08 00 00` | 62 | rcx=this, rdx=wrapper（rcx=0xA80新对象），返回 this | 0x4E941D 写 vptr 0x214D0B8；强 |
| FollowNpc 外层工厂/构造 | 0x4E8BD0 | `48 89 5C 24 10 48 89 74 24 20 48 89 4C 24 08 57 48 81 EC A0 00 00 00 48 8B F1 B9 20 01 00 00 E8 ?? ?? ?? ?? 48 8B D8 48 89 84 24 B0 00 00 00 48 85 C0 74 ?? 33 D2 48 8B C8 E8 ?? ?? ?? ?? 90 48 C7 83 10 01 00 00 00 00 00 00` | 74 | rcx=返回结果对象指针（0x38B），返回该指针；内部 new 0x120 | 0x4E8C25 写 vptr 0x214CEA8；注册时 0x4E9052 取此函数指针；强 |
| Pl0000Impl::update 入口 | 0x571E50 | `48 8B C4 48 89 58 18 48 89 70 20 57 41 54 41 55 41 56 41 57 48 81 EC 80 02 00 00 C5 F8 29 70 C8` | 32 | rcx=Pl0000Impl*，void | vtable 0x2156D80[+0x30]，调 0x9EFC0 基类 tick；高可信候选 |
| Pl0000Impl::updatePhotoMode | 0x5707D0 | `48 8B C4 48 89 58 10 48 89 70 18 48 89 78 20 55 41 54 41 55 41 56 41 57 48 8D A8 38 FF FF FF 48 81 EC A0 01 00 00 C5 F8 29 70 C8 48 8B 05 ?? ?? ?? ??` | 50 | rcx=this，void | vtable 0x2156D80[+0x10]，0x5711B6 自引 0x2157018；强 |
| Pl0000Impl 构造 | 0x565520 | `48 89 5C 24 18 48 89 6C 24 20 48 89 4C 24 08 56 57 41 56 48 83 EC 50 C5 F8 29 74 24 40 C5 F8 29 7C 24 30` | 35 | rcx=this(ctrl+0x10), rdx=wrapper | 0x56554F 写 vptr 0x2156D80；强 |
| Pl0000 外层构造 | 0x614C50 | `48 89 4C 24 08 53 55 56 57 41 56 48 83 EC 50 0F B6 FA 48 8B F1 33 ED 33 D2 E8 ?? ?? ?? ?? 90 48 8D 05 ?? ?? ?? ??` | 38 | rcx=this(0x760), dl=createImpl，返回 this | 0x614C6F 写 vptr 0x216E688；0x614D8C 构造 ctrl+0x10 的 0xC640 Impl；强 |
| Pl0000 单实例工厂 | 0x6151B0 | `48 89 5C 24 10 48 89 74 24 18 48 89 4C 24 08 57 48 81 EC 90 00 00 00 48 8B F1 B9 60 07 00 00 E8 ?? ?? ?? ??` | 36 | rcx=输出 0x38B 结果，无 this；分配 0x760 | 0x6172DC 取此指针作为 Pl0000 工厂；调用 0x614C50(dl=1)；强 |
| PlayerManager::update | 0x62D460 | `40 57 48 83 EC 60 80 79 20 00 48 8B F9 48 89 5C 24 78 C6 41 21 00 0F 84 ?? ?? ?? ?? 83 B9 BC 14 00 00 06` | 35 | rcx=PlayerManager*，void | 由 0x62BE30 注册、0x125F6D0 命名为 app::PlayerManager::update；调度器动态调用；强 |
| PlayerManager update 注册初始化 | 0x62BE30 | `48 89 5C 24 10 48 89 74 24 18 55 57 41 56 48 8D 6C 24 B9 48 81 EC E0 00 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 45 3F 48 8B F9 E8 ?? ?? ?? ??` | 48 | rcx=PlayerManager*，void | 0x62C10F 引用该名字，0x62C119 调 0x125F6D0；强 |
| 类型工厂通用 invoke | 0x104A430 | `48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 30 49 8B F0 48 8B EA 4C 8B 41 08 8B 11 48 8B 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8B 58 50 48 8B 78 58 48 3B DF 74 ?? 0F 1F 80 00 00 00 00` | 64 | rcx=type key 指针，rdx=out，r8=arg；void | 遍历 builder+0x50 调用 0x10484B0；支撑 `0x6151B0` 生成链；只作静态定位，不先 Hook |
| 实体槽登记核心 | 0x1B54BF0 | `48 89 5C 24 18 55 56 57 41 56 41 57 48 83 EC 50 49 8B E9 4D 8B F0 48 8B FA 48 8B F1 48 8B D1 48 8D 8C 24 80 00 00 00` | 39 | rcx=store，rdx=newEntity*，r8/r9=store+0xC8/C0 值，void | 置槽 active=1、generation、写 [newEntity+0x258]=store、[slot]=newEntity；强 |
| 实体登记 thunk | 0x1CF49F0 | `4C 8B 89 D0 00 00 00 4C 8B 81 C8 00 00 00 E9 ?? ?? ?? ?? CC CC CC CC CC CC CC CC CC CC CC CC CC` | 32 | rcx=entity，尾跳 0x1B54BF0 | 读 entity+0xD0/+0xC8；0x14BEE00 的 `mov rcx,[rcx]` 后跳此；强 |

### 9.1 Hook 候选与限制（仅静态候选，未安装）

- **A（首选观察点）FollowNpcImpl update：**函数入口 `0x4EA830`（AOB 41B）普通
  Win64 detour；最小 hook 必须保存原 27B 到 trampoline（两处 rel32 call/jmp 要由
  detour 库重定位），不要在未确认目标存活/可写保护前安装。
- **B（对照/观测）Pl0000Impl update：**`0x571E50`（AOB 32B，入口不需要 RIP 重定位
  才能吃前 32B，但普通 detour 仍要处理后续 rel32 trampoline）。
- **C（全局节拍/受控角色观测）PlayerManager::update：**`0x62D460`（AOB 35B），
  rcx=PlayerManager*；可在调用原函数前后读取 `[this+0x2238]` 与解析出的 Pl0000。
- **D（阶段观察）updatePhotoMode：**FollowNpcImpl `0x4EA2C0`、Pl0000Impl `0x5707D0`；
  它们不是每帧 update，除非确认进入照片模式流程，否则不要作为 E0 主门。
- **E（只读登记观测候选，不优先安装）实体槽登记核心：**`0x1B54BF0`（AOB 39B，
  rcx=store、rdx=新实体*、r8/r9=[store+0xC8/+0xD0]）及 thunk `0x1CF49F0`（AOB 32B）。
  它把 `[slot]=newEntity`、active+0x12=1、gen+0x10，并把 `store`/token 写到
  `newEntity+0x258/+0x260`；是“等价 EntityList 入列”的可观测入口。因调用面覆盖
  各类实体，且 `0x6151B0` 返回 holder 到具体 entity 创建者的静态关联被类型擦除
  callback 截断，不把它当 E0 主 Hook 或盲接逻辑；需动态验证参数/调用批次后才可上。
- **工厂观察点：**`0x6151B0`（Pl0000 单实例，AOB 36B，rcx=out 0x38B holder）与
  `0x4E8BD0`（FollowNpc，AOB 74B）；它们本身只生成 0x38B holder，不在内部写
  任何 EntityId 槽，不能把它们误当“实体入列 Hook”。实体登记入口是 `0x1B54BF0`。

## 10. 硬缺口对账（静态版本，已闭合）

| 用户硬缺口 | 结果 | 关键 RVA/证据 | 可信度 |
|---|---|---|---|
| FollowNpc vtable / 构造 / 生成 / update | 完成（update 为强语义候选） | vtable 0x214CEA8(26槽)，工厂 0x4E8BD0；Impl vtable 0x214D0B8(92槽)，构造 0x4E9400，update 槽 +0x30→0x4EA830/完整体0x4EA850；updatePhotoMode 0x4EA2C0 自引名 | 高/强 |
| Pl0000 vtable / 构造 / 生成 / update | 完成（update 为强语义候选） | wrapper 0x760/vtable 0x216E688(26槽)/ctor 0x614C50/factory 0x6151B0；Impl 0xC640/vtable 0x2156D80(83槽)/ctor 0x565520；update 槽 +0x30→0x571E50；updatePhotoMode +0x10→0x5707D0 自引名 | 高/强 |
| Pl0000 → EntityList 注册路径 | **完成（术语纠正 + 登记/解析闭合）** | 二进制无 EntityList 类/RTTI/符号；6 个同名串均为组件属性。真实等价物是 24B EntityId 槽表：登记 `0x1B54BF0`（active+0x12、generation+0x10、`[slot]=entity`、`[entity+0x258]=store`/`[entity+0x260]=token`），入口 `0x1CF49F0←0x14BEE00←0x126F6A0`；解析 `0x1272880→0x1B54F50→Entity*→0x1283CF0/0x1282840(entity+0x178 组件表)→BehaviorComponent→0x84BB0→app::Pl0000`。生成端 `0x104A430→0x6151B0→0x614C50→0x565520` | 登记/解析链强；工厂到具体 Entity 创建者的唯一调用由类型擦除层动态调度，故不写单一静态 callsite |
| PlayerManager::update / 调用者 / 受控角色 | 完成 | 注册体 0x62D460（rcx=PM*）；0x62BE30@0x62C119 调 0x125F6D0 注册名 app::PlayerManager::update；0x62D4E5/0x62D58E 从 PM+0x2238 → BehaviorComponent → Pl0000；0x628900 比较 YKM/RYU→PM+0x2268→+0x2264；0x629610 处理模型索引 0..3 | 高/强 |
| AOB + 调用约定 + Hook 候选 + 证据/可信度 | 完成可验证清单 | 14 条 AOB 全部在 .org .text 唯一命中；见 §8.7、§9 表、`output/aob_candidates.json`、`tools/aob_verify.py`；含新登记的实体槽登记核心 0x1B54BF0 与 thunk 0x1CF49F0；均为候选未安装 | 高（静态唯一性）；Hook 仅候选 |

**边界说明**：所有登记/解析的写读规则与两个端点的函数入口都已有原始字节与唯一 AOB。
`0x6151B0` 工厂被 `0x104A430` 的通用类型工厂回调动态调度，工厂返回的 0x38B holder
不会静态直接 `call` 到某个具体的 `0x1B54BF0` 被调点；要用运行时 trace 确认某个
**具体** Pl0000 创建者如何把 holder 挂到哪个 Entity，属于动态验证/未来 E0 落地步骤，
不改变上述静态入口与注册机制的闭环。未安装任何 Hook、未启动游戏、未改内存或二进制。

## 11. 阶段 A 实机观测（2026-12-25，A1.0 → A1.1）

本节是**运行时观测**，与前文的纯静态证据分开。A1.0 全 14 条门控实测 `12/14`，按设计
没有安装 Hook；A1.1 用 required（3 条主 Hook 入口 + 2 条解析辅助）门控后真实运行成功。
完整证据：`研究/证据/NG4-阶段A-A1.1-实机日志-2026-12-25.md`（原始日志
`J:\SteamLibrary\steamapps\common\NINJAGAIDEN4\Ng4Coop\ng4-diag-a1.log`，pid 31892）。

### 11.1 两条 AOB MISS 的更正

- `0x4EA830` 前 27B 与 `.org` 一致；`+27..+31` 运行时是 `90 72 22 57 6C` 而非 5×`CC`。
- `0x1CF49F0` 前 19B 与 `.org` 一致；其后运行时仅 1 个 `CC`，再后是有效指令而非
  13×`CC`。两处都没有 `E9/FF25` 入口跳转，**不是旧 Mod 改写入口**；原 AOB 包含
  非代码 padding 导致 MISS。修正（AOB v2）：
  - FollowNpcImpl::update：41B 模式中这 5 个 padding 改 `??`，其余含下一函数字节不变；
  - 登记 thunk：缩为 19B 前缀 `4C 8B 89 D0 00 00 00 4C 8B 81 C8 00 00 00 E9 ?? ?? ?? ??`。
  `aob_verify.py` 在 `.org` 重新验证：14 主 + 2 辅助仍每条唯一；JSON 已更新。

### 11.2 实机确认的只读 Hook 链路（强）

- 三个观察 Hook 均 `hook.install ... status=OK`，`hook.ready count=3`；无 abort/unhandled。
- PM callback 15360 次；`pm.state` 持续给出 `vtable_ok=1`。两个真实 EntityId 状态：
  1. pm call 166 / 12:25:57.602：store `0x37f68cb1900`, token `0x01012ba1`（index 76705, gen1）,
     entity `0x37f943b1200`, behavior `0x37f9434e380`, Pl0000 `0x37f943d0000`, vtable `0x216e688`;
  2. 12:28:16.202 过渡后，pm call 6085 / 12:28:17.827：store `0x37f68cb1900`, token `0x01012540`
     (index 75072, gen1), entity `0x37fa60acc00`, behavior `0x37fa6100080`,
     Pl0000 `0x37fa62b3000`, vtable `0x216e688`。
- PM 调用者/backtrace 固定 `0x1267010 > 0x126aa5f > 0x126c9e9 > 0x102c66b > ...`。
- `0x6151B0` 工厂实机命中 2 次，每次在 PM 状态切换前约 17–22ms，`vtable_ok=1`：
  - call1 out `0x9cfb1fee60`, holder `0x37f94040450`, Pl0000 `0x37f943d0000`;
  - call2 out `0x9cfb2fee00`, holder `0x37fa6020d90`, Pl0000 `0x37fa62b3000`;
  - 两次 caller_rva `0x10484c5`，backtrace 都是
    `0x10484c5>0x104a4a2>0x1b7b2e1>0x1b7b7e0>0x1b7fdd9>0x12da739>0x12da2ed>0x62ba58>0xc5f5b6>0x1bd692d>0x1dd8d5d>0x1bd8fb1`。
    静态函数/调用点映射见 A1.1 实机日志证据 §3.1；`0x1283300` 是 `add rcx,0x10; jmp 0x1b7b780`，
    `0x1283c50` 是 `...; jmp 0x1b7f790` 的尾跳 thunk。运行时证实这是普通流程中
    **真实 Pl0000 的懒创建链**（`0x62b9f0` callback → `0x12da2b0` → … → `0x1b7b200` →
    `0x104a430` → `0x6151b0`），不是直接 spawn 一个可玩角色。

### 11.3 实体登记 Hook 的负结果（修正前文过度概括）

- 整场 `0x1B54BF0` 只命中 1 次：entity `0x37f4a071400`, store `0x37f4a0b3a00`,
  caller_rva `0x126f6ec`, slot `0x37f66278d68`, token `0x01000007` (index7, gen1)；
  backtrace 经 `0x126f6ec > 0x126f8e5 > 0x126f785 > 0x6b0225 > 0x104b420 ...`，
  与已知 `0x126F6A0` MainGameInstance 创建 recipe 一致。
- 它**不是**受控玩家（后者 store `0x37f68cb1900`, index 76705/75072）。所以 `0x1B54BF0`
  至少对 MainGameInstance 这类实体成立，但**不能概括为普通场景实体的通用入列入口**。
  正常场景/角色的 Entity 建表路径本轮未捕获，原文“实体入列/注册路径闭合”仅对
  已观测的 MainGameInstance 类对象和解析规则成立，通用 scene entity 创建仍是缺口。
- 下一步应先静态追 `0x62b9f0` / `0x1b7f790` 一带的所有者/调用源，再决定下一支只读探针；
  在没拿到 entity 创建 caller 前不进入 spawn 测试。

### 11.4 A1.2 深栈实测补充（同日）

- 修正后的 AOB 全表实机 `main_unique=14/14 aux_unique=2/2 all_unique=1 gate=PASS`；三个 Hook 正常。
- `entity.register` 仍只有 MainGameInstance 一次，`entity_vtable_rva=0x2326128`，坐实前条
  “不是普通角色实体”的结论；普通场景 Entity 创建仍缺口。
- 24 帧 backtrace 显示两次 Pl0000 工厂调用的来源不同：首次经 `0x1bd8fb1` 之后接
  `0x1267010...` 通用调度；第二次（12:45:13.412，tid27860，新 Pl0000 `0x5e54a277000`）
  改走 `0x62b8a0 → 0x62c370 → 0x62d130 → 0x1a75c0 → 0x8d1e40 → 0x8d1db0`
  等，`0x8d1db0` 引 `pt::engine::game::SceneObjectState`，`0x12e0c44` 设 `edx=5` 并调用
  setter `0x12dfbe0`；高可信这是 **SceneObjectState=5 → PlayerManager 模型/状态刷新 → 回调 →
  Pl0000 创建** 链。24 帧上限到 `0x1296c03` 外仍未看到上游 caller。
- 详表与地址映射：`研究/证据/NG4-阶段A-A1.2-实机日志-2026-12-25.md`。

### 11.5 A1.3 48 帧实测与正常 Entity 分配入口（同日）

- `main_unique=14/14 all_unique=1 gate=PASS`；`entity.register` 仍仅 MainGameInstance 一次。
- `pm.state` 实机多出两个字段：`entity_vtable_rva=0x22e1e40`、`behavior_vtable_rva=0x2322da8`。
  前者是普通 Entity 的 vtable。`0x22e1e40` 的唯一构造引用点 `0x12839dd` 在函数
  `0x12839d0`；其唯一直接 caller 是 `0x12da394`，位于 **`0x12da350`**：
  `mov ecx,0x870; call 0xfec6d0` → `call 0x12839d0`（设 vptr）→ 初始化并返回 Entity。
- `0x12da350` 的三个 caller 为 `0x12da490`（返回点 0x12da4fd）、`0x12da1c0`（0x12da1fe）、
  `0x12d4920`（0x12d4944）。其中 **`0x12da490` 已在工厂链上**（`0x62b9f0→0x12da2b0→0x12da490`）：
  它在 `0x12da4fd` 调 `0x12da350` 分配 0x870 Entity；随后在 `0x12da734 call 0x1283c50`
  → `0x1b7f790` → `0x1b7b780` → `0x1b7b200` → `0x104a430` → `0x6151b0` 创建该 Entity 的 Pl0000
  （返回地址 `0x12da739` 正是 backtrace 帧）。**这是目前高可信的正常角色 Entity 分配/创建链**；
  `0x1B54BF0` 只是 MainGameInstance 这类对象的另一套登记路径。
- 48 帧仅把 0x1296c03 的 caller 缩到 `0x1b8d080`（返回 0x1b8d0e7），之后接通用调度
  `0x1267010…0x102c66b`，随后栈空；无需再加深。详见 `研究/证据/NG4-阶段A-A1.3-实机日志-2026-12-25.md`。
- 下一步只读 Hook `0x12da350`，验证调用参数/次数和返回 Entity；仍不生成、不写对象。

### 11.6 A1.4 实机：分配器确认 + 反查需求

- A1.4 实机 `main_unique=14/14 aux_unique=3/3 required_unique=6/6 gate=PASS`，四个 Hook 正常。
- `0x12da350` 命中 7476 次（`alloc_calls=7476`），三种 caller 返回 RVA 均活：
  `0x12da203:178`（0x12da1c0）、`0x12d4949:7219`（0x12d4920）、`0x12da502:79`（0x12da490）。
  149 条抽样 `entity.alloc` 全部 `vtable_rva=0x22e1e40 vtable_ok=1`，证明它就是该 vtable 类型
  Entity 的分配/构造包装；不再只是静态候选。
- `pm.state changed=1` 两次（call3779 → entity 0x274022a1c00，token 0x01012ba1；
  call4912 → entity 0x274c81a0600，token 0x010125a0），实体 vtable 均 0x22e1e40。
  但 A1.4 的 `alloc_match` 只与“最后一次分配”比较，且 149/7476 的抽样不含这两个指针，
  所以 `alloc_match=0` 不能否定关联，也还没有“同一指针”的实机证明。
- 下一步 A1.5：65536 条分配历史环，在 PM changed=1 时反查该指针 → `pm.alloc_match found=1`
  给出 `alloc_seq/caller/args`。详见 `研究/证据/NG4-阶段A-A1.4-实机日志-2026-12-25.md`。

### 11.7 转纯静态主线后的结论（2026-12-25）

详见 `研究/证据/NG4-静态逆向-通用Entity构造与Pl0000路由-v2-静态交付.md`、工作稿 v1 和
`研究/静态逆向/output/aob_static_route_candidates.json`（6 条 exact route AOB）。

- 通用普通 Entity 走 `0x12da350`（0x870、ctor `0x12839d0`、vtable `0x22e1e40`）；其
  caller 返回点 `0x12da203`（0x12da1c0，声音）、`0x12d4949`（0x12d4920，
  `SceneObject::updateBehavior()` 回调/子对象工厂）、`0x12da502`（0x12da490，通用 builder）。
- `0x12da490` 用新 GUID `0x102f5a0`、调 `0x12da350`、再 `0x1283c50→0x1b7f790→…→0x6151b0`；
  ABI 至少 `rcx,rdx,r8,r9,arg5,arg6`。`0x12da2b0` 是两参数零默认包装；`0x12da300` 保留 r8 为 arg5。
- `0x51d910` 由 `0x51f070` 调用、已知用 `0x12da2b0` 创建 Entity 并写名称字面量
  `HelpNpcSpawner`，是 NPC 侧调用通用创建链的静态证据；尚未证明它solo生成可见 NPC。
- 最小静态验证候选 T1：在 PM 可用时取
  `ctx=0xf17ea0(PM)`、`template=0x12bf3c0(PM+0x38)` → 调一次 `0x12da2b0(ctx,template)`；
  不写 PM+0x2238，检查返回的新 Entity/其 Pl0000。本候选**未执行**，也无新测试包。

### 11.8 B1 一次性生成功能包（2026-12-25，已构建、待用户实机）

按 T1 实现独立包 `ng4-spawn-b1` v0.1.0（`dist/Ng4SpawnB1-0.1.0.zip`，
SHA256 `5C694B21786D262E5D89D00A17E4E8FF9F42DDDD84A6BD75782BB1F27D429B57`）。
新增 `src/Ng4SpawnB1/{b1_core.cpp,b1_core.hpp,winmm_b1.cpp}` 与
`scripts/build-spawn-b1.ps1`；日志独立为 `Ng4Coop\ng4-spawn-b1.log`。四个只读 Hook 与
分配环继续保留；新增 3 条 exact AOB 核实 `0x12da2b0`/`0xf17ea0`/`0x12bf3c0` 后，
在 PM.update 返回且当前 Pl0000 vtable_ok 的条件下，等 120 次 PM 回调后**只调一次**
`0x12da2b0(0xf17ea0(PM), 0x12bf3c0(PM+0x38))`。不写 PM+0x2238。

- 构建：`RESULT PASS main=14 aux=3`，3 条 spawn exact AOB 在 .org 各唯一；`-Wall -Wextra` 无告警。
- 宿主机 LoadProbe exit0，可在独立日志见到 `build=B1 spawn_probe_version=0.1.0`。
- 宿主机 failprobe 25 秒超时后 `hook.abort reason=required_aob_not_unique hooks_installed=0`，
  未调用 builder。
- 待用户实机结果才可判定 T1；不得把本包存在说成已生成成功。

### 11.9 B1 实机成功（2026-12-25）

用户实机 B1：主菜单早期生成第二个可见可操作的八云（可移动、切换装备、跳跃）。两次主进程
（pid 6352、12648）均成功：`spawn.return new_entity` 分别 `0x3fd86465000` / `0x306cc930000`，
`vtable_rva=0x22e1e40 vtable_ok=1`；新 EntityId token `0x01012b7e`（index 76670），
`resolved_matches=1`；`pl0000.factory` 第2次产生 `Pl0000`，其 vtable `0x216e688 vtable_ok=1`。
证明 `0x12da2b0(0xf17ea0(PM), 0x12bf3c0(PM+0x38))` 能创建完整玩家八云型 Entity。

不足：B1 在第一个有效 PM 状态（主菜单）就 spawn.arm/attempt 一次，之后不会在关卡内再生成；
用户进可操作关卡只看到原主角。详细记录：`研究/证据/NG4-阶段B-B1-一次性生成实机结果-2026-12-25.md`。

### 11.10 B2 关卡内触发（已构建，待实机）

`dist/Ng4SpawnB2-0.2.0.zip`（ZIP SHA256 `25D5545D610CE9F7B2981C153233A23B2D8A01311A0E0F05BBA0E182B2DDD692`，
DLL SHA256 `C7ECEA502E835E914E5844D0A926CEA8485BC6563240E964763793236CB7AB12`）：首次有效状态只
记录 `spawn.baseline`，之后 token 或 ctx 变化则等120次回调自动一次；或者关卡内按 F8
（`spawn.hotkey`）手动触发。独立日志 `Ng4Coop\ng4-spawn-b2.log`。仍只尝试一次、不写 PM+0x2238。
说明：`文档/阶段B-关卡内生成试验-B2-说明.md`。

### 11.11 B2 实机：关卡内生成成功但异常 / B3 Transform 复制

- B2 日志显示：进关卡后 token `0x010125a0`、ctx 变化，`spawn.arm`→`spawn.trigger`→`spawn.begin`；
  new Entity `0x4279227b600` / `0x5abd6a08c00`，vtable `0x22e1e40`，EntityId token
  `0x01010ef0` / `0x01010ef2`，resolved_matches=1，Pl0000 `vtable_rva=0x216e688`。关卡内
  `pl0000.factory` 第3次返回的 Pl0000 与 `spawn.pl0000` 一致。说明关卡内 builder 也成功。
- 用户观察：进关卡后周期性失控、黑屏、少量扣血（类似地形杀但留丝血）；看不到新实体。
  PM token 保持 `0x010125a0`，entity 仍是原主角，same_as_current=0。推断：新 Entity 缺少原主角
  加载后获得的位置/出生点后续，卡在默认无效位置，反复触发地形杀类反馈（B2 未记录 Transform，未直接证实）。
- B3 在生成成功后调用游戏自身 setter 复制当前主角 Transform：get_behavior(PM+0x2238) 与
  new_behavior → 0x1272a10(+0x110) 得 state；0x1273990(new_behavior+0x110, src_state+0x80)
  / 0x1273930(..., src_state+0x90)。静态依据来自 0x51f070 的 HelpNpcSpawner 放置路径；
  1b57de0 写 state+0x80，1b57c20 写 state+0x90 并验 quaternion 点积。新增3条 exact AOB。
- B3 构建：`dist/Ng4SpawnB3-0.3.0.zip`（ZIP SHA256
  `0DB7C71C47E660D8419E04E1E797DE24738B54C72709C0EC286B636956FCFCB8`，DLL SHA256
  `A9FC0E2FC68CBBD9C00863C46D07D586C921B3DBF26F03C42946BC432084BE25`）。6 条 spawn exact AOB
  在 .org 唯一；主14+辅3 selftest PASS；-Wall -Wextra 无告警；LoadProbe exit0。待实机。
  证据：`研究/证据/NG4-阶段B-B2-实机异常-2026-12-25.md`；说明：`文档/阶段B-关卡内Transform复制-B3-说明.md`。

### 11.12 B3 未运行（AOB MISS）→ B4 手动指针链

- B3 实机主进程 pid10540 日志 5962 字节：主+辅 PASS；spawn 规则 0..4 OK，但
  idx=05 `spawn_transform_state`（0x1272a10，12B，.org 唯一）运行时 hits=0 MISS；
  `spawn.abort reason=route_aob_not_unique hooks_installed=0 attempted=0`。
  因此没有安装 Hook、没有调用 builder、没有 Transform 复制；该次“无异常但看不到”
  不是 B3 的实验结果。**B3 0.3.0 不可用。**
- B4 0.4.0 删除这条 state AOB，直接按 0x1272a10 的静态逻辑读
  `holder=[behavior+0x118]; state=[holder+0x28]`；仍用已通过运行时 AOB 的
  `0x1273990/0x1273930` 设置新 Entity 的位置/旋转。kSpawnRules 5 条；其余同 B3。
- `dist/Ng4SpawnB4-0.4.0.zip` ZIP SHA256
  `63452681C68FB7C40BC544612DE0E214702AAFB61B6F543743A9F67DDEA4B3`；DLL SHA256
  `6D98EF41CE92E0AEF4E693E85685B02BFF5ABD80F185AA11ED73D0658C9EE1E6`。
  构建 PASS、5条 spawn exact AOB `.org` 唯一、无条件警告；LoadProbe exit0。
  待实机：`Ng4Coop\ng4-spawn-b4.log`。证据：
  `研究/证据/NG4-阶段B-B3中止-B4手动Transform链-2026-12-25.md`。

### 11.13 B4 实机：生成成功但 Transform state=0（取错对象）→ B5

- B4 日志（122389B/487行）`spawn.aob.ready rules=5 all_unique=1`，关卡内 new_entity
  `0x3bd54868200`、vtable `0x22e1e40`、id_token `0x01010ef2` resolved_matches=1、
  Pl0000 `0x3bd5443d800` vtable0x216e688 vtable_ok1。builder 成功。
- `spawn.transform.read current_behavior=0x3bd4a0eb180 new_behavior=0x3bd542dae00
  src_state=0 dst_state=0` → `spawn.transform.abort reason=state_null`。没有调用 setter。
  用户体感与 B2 相同＝位置没修。
- 原因：0x84840 返回的 BehaviorComponent ≠ 0x12ec860/0x1284070 返回的对象。
  0x1284070(e)= `add rcx,0x10; jmp 0x1b80ca0`，`1b80ca0: mov rax,[rcx+0x740]` →
  **[entity+0x750]**。原版 0x62b9f0 紧随 builder 后正是：call 0x1284070 → 判非空 →
  rbx=rax+0x110 → `0x1273990(rbx, PM+0x14f0)` → `0x1273950(rbx, PM+0x1500)` → 清空 PM 字段。
  B4 用 Behavior 的+0x110 当然 state=0。
- B5：直接读 `aux=[entity+0x750]`（new/current 各一），state 仍按 `[aux+0x118]→[+0x28]`；
  `0x1273990(new_aux+0x110, src_state+0x80)`、`0x1273930(..., src_state+0x90)`。
  `0x1273950` 经0x1b57c80 把 Euler 转四元数写state+0x90；B5 用0x1273930直接复制四元数。
- B5 制品：`dist/Ng4SpawnB5-0.5.0.zip` ZIP SHA256
  `493D0E0789E563A276F4BC891B3672E276B73C1795AE0E27981264C9EFF44CA8`，DLL SHA256
  `6BCBA5FAAFC491D368FE7531120EDD04D7ACC0DC2C00E211A5E9100C037E85C3`。
  5条spawn AOB不变、主14+辅3 PASS、warnings none、LoadProbe exit0。待实机。
  证据：`研究/证据/NG4-阶段B-B4-实机结果-B5正确Transform来源-2026-12-25.md`。

### 11.14 B5 实机成功：关卡内第二个可见八云，Transform 假设闭环

- B5 主进程 pid2676：`spawn.aob.ready rules=5 all_unique=1`，14:07:05.000 `spawn.trigger`
  → `spawn.return new_entity=0x5182c687600`，EntityId `0x01010ef2` resolved_matches=1，
  Pl0000 `0x5182c59f800` vtable0x216e688 vtable_ok=1。
- `spawn.transform.read`：`current_aux=0x518280a3f80 new_aux=0x5182c305900
  src_state=0x518283d2a00 dst_state=0x5182c0c7900 src_ok=1 dst_ok=1`；
  before new pos=(0,0,0) rot=identity，before current pos=(101.12392,-66.92516,-24.9851)
  rot=(0,0.90631,0,-0.42262) (浮点)；after new 与 current 原始位完全相同；
  `copied_position=1 copied_rotation=1`。**“新 Entity 没被原版放置、留在原点”静态/实测假设成立。**
- 用户反馈：成功在主角旁生成原皮八云，操作与主角**完全同步**；截图显示两名角色同屏。
  日志没有二次 spawn 或异常；到 14:08:16 共 pm_calls=4536，PM 仍指向原主角。
- 下一阶段：输入仍然共用，从“同步分身”转向独立控制/跟随 AI。证据：
  `研究/证据/NG4-阶段B-B5-实机成功-2026-12-25.md`。

### 11.15 B6：只冻结新 clone 的 Pl0000Impl::update（待实机）

- 静态：wrapper vtable 0x216e688 entry `0x917b0` → `mov rcx,[rcx+0x28]; mov rax,[rcx];
  jmp [rax+0x30]`；Impl vtable 0x2156d80 第6项 = 0x571e50 = `Pl0000Impl::update`。
  `0x571e50` 前14字节是 `mov rax,rsp; mov [rax+18],rbx; mov [rax+20],rsi; push rdi; push r12`，
  恰在 push r13 前，可 steal14；原 main AOB `pl0000_impl_update` 已存在。
- B6 在 B5 生成+Transform 之后读取 new wrapper+0x28 的 new_impl，核对 vtable0x2156d80 且
  distinct from current_impl，然后新增第5个 Hook `pl0000_impl_update`：先放行该 Impl 60 次
  update，之后仅当 `rcx==new_impl` 时 return 跳过 trampoline；原主角 Impl 不匹配照常执行。
  日志 `b6.arm/b6.seen/b6.freeze.skip` + `diag.summary b6_impl_calls/b6_skipped`。
- 制品 `dist/Ng4SpawnB6-0.6.0.zip` ZIP SHA256
  `BB85EE582DA7A3665AF2FC8D0C7CE1B515C711523FD574C2883D4F9437AA6C99`；DLL SHA256
  `35D3E0DE7353574C73304C529090898699B280FE7C21A7087B93DBA8707D0B5D`。构建 PASS,
  5条 spawn AOB 唯一, -Wall -Wextra 无告警, LoadProbe exit0。日志 `ng4-spawn-b6.log`。
  文档：`文档/阶段B-同步解除验证-B6-说明.md`；证据：`研究/证据/NG4-阶段B-B6-设计-输入同步冻结-2026-12-25.md`。

### 11.16 B6 实机成功：冻结新 Impl update 解除同步

- 主进程 pid23004；五 Hook 全装（新增 pl0000_impl_update 0x571e50 stolen14）；关卡内
  `spawn.return new_entity=0x34f8e7dba00`，pl0000 wrapper `0x34f8e499800`，vtable ok，
  transform.done reused B5 copy 成功。
- `b6.arm`: new_impl `0x34f8e6aa010` vtable `0x2156d80`; current_impl `0x34f72a8c010`,
  distinct=1; warmup=60、freeze_at_updates=1084。
- `b6.seen call=1025` → `b6.freeze.skip call=1084` → summary 14:35:25:
  `b6_impl_calls=2322 b6_skipped=620`（冻结后约一半 update 被跳过），PM 仍指原主角
  (`pl0000=0x34f727e4000`, vtable_ok=1)。用户确认：成功生成，第二个八云不会一起动了。
- 结论：同步输入挂在 Pl0000Impl::update 的每帧路径；下一步需在 update 内只遮断输入子路径，
  保留动画/物理，然后可接 AI 或远端输入。证据：
  `研究/证据/NG4-阶段B-B6-实机成功-2026-12-25.md`。

### 11.17 B7：只清空新八云的 BehaviorComponent 当前 behavior（待实机）

- 0x84840 返回的 BehaviorComponent：type-id 0x20C9C30 后为
  `pt::engine::game::BehaviorComponent`；vtable **0x2322da8**（12槽），构造 `0x15db320` 写
  vptr@0x15db359。`+0x1c8` = 当前 behavior 指针，`+0x214` = 标志。
- vtable槽10 **0x15dc700**：`current=[b+0x1c8]`; 若非空调用 current->vtable[0x30]()；
  `[b+0x214]=1`; call 0x1283220(b); `[b+0x1c8]=0`。这是“结束并清空当前behavior”。
- B7 基于 B5：生成+Transform 成功后，在 new_behavior 上校验 vtable 0x2322da8、槽10
  fn==0x15dc700、current 非空，记录 current 指针/vtable，然后只调用槽10。**不装 B6 的
  pl0000_impl_update Hook**，全体 update 照常，以期保留动画/物理。
- `dist/Ng4SpawnB7-0.7.0.zip` ZIP SHA256
  `B57FC71079A7105C2F50F196EAB63AF07B371857518C9A15B21D3F5A819B0BFA`；DLL SHA256
  `B0D4A93D1E6491B7F8D50421412CFB9B1BFC2C3A68930B0FCE268C44393612AA`；ZIP 339229B，
  DLL 911872B。构建 PASS、5条spawn AOB唯一、-Wall -Wextra 无告警、LoadProbe exit0。
  日志 `ng4-spawn-b7.log`；证据 `研究/证据/NG4-阶段B-B7-设计-行为层解耦-2026-12-25.md`。

### 11.18 B7 实机负结果：+0x1c8 是 Pl0000 wrapper，不是 current behavior

- B7 两次主进程（pid5788/29844）均正常生成+Transform：new entity `0x30578b87600` /
  `0x4bf83517600`，vtable ok，resolved_matches1，transform done。
- `b7.pre current_behavior` 逐值等于当次 `spawn.pl0000`（如 0x30578e49800），
  `current_vtable_rva=0x216e688`（Pl0000 wrapper），不是 PlayerControlBehavior。
- 调用 slot10 `0x15dc700` 后 `b7.after current_behavior=0 flag_214=1 cleared=1`。
  clone 被清掉/不再显示，用户确认“没生成新八云，F8也没有，没黑屏循环”。
  说明 +0x1c8 是 wrapper/owner 链接，不能用来停输入；B7 负结果，不复用。
- 附带：0xCEB2D0 = PlayerControlBehavior type getter → vtable 0x220DE98（21槽）；
  对象 0x28 字节，非空槽0/1/2/4/15/16/18/20，无直接每帧 update 槽。
- 下一步 B8 候选：恢复 B5，只读遍历新 Impl/BehaviorComponent/新 Entity 的指针字段，
  找 vtable==0x220DE98 的真正 PlayerControlBehavior 实例。详细：
  `研究/证据/NG4-阶段B-B7-实机结果-负结果-2026-12-25.md`。

### 11.19 B8：回退到 B5 后只读扫描 PlayerControlBehavior 实例（待实机）

- B8 = B5 生成+Transform；之后不冻结/不清空，只读扫描 new/current 的 Entity (0x870)、
  Pl0000 wrapper(0x760)、Impl(0xC000)、BehaviorComponent(0x400)、aux(0x1000) 的 qword
  指针字段，把首 qword==0x140000000+0x220DE98 的对象记为 `b8.hit`。
  日志 `b8.config/root.behavior_component/scan/hit/done`，无新 Hook。
- 制品 `dist/Ng4SpawnB8-0.8.0.zip` ZIP SHA256
  `B303C3BA4DC7F39D1FF2293F9B54CED44E6E286C82C9241B6A46A9595393BE1C`；DLL SHA256
  `13BDAD3C2F01B4332C0FC70AEFCC2CE459064AB0D65C53291F8BC68A26A2605D`；ZIP 339407B,
  DLL 912896B。构建 PASS、5条spawn AOB唯一、无告警、LoadProbe exit0。
  文档：`文档/阶段B-定位B8-PlayerControlBehavior扫描-说明.md`。

### 11.20 B8 实机：10根全扫完零命中；B9 改为全局内存前后对比

- B8（pid17812）正常生成：new_entity `0x57ae05e2800`、Pl0000 `0x57ae06a7000`、transform done。
  `b8.scan` 10 个根全部 checked==want：new/current 的 entity 0x870、pl0000 0x760、impl 0xc000、
  behavior0x400、aux0x1000，**全部 hits=0**，`b8.done total_hits=0`。
- 用户另测共享输入下：切武器只能在头两个间切换、锁定抽搐 → 两份 Pl0000 双处理同一输入的旁证。
- B9：B5 生成+Transform，builder 前、生成后各做只读全局私有内存扫描（MEM_PRIVATE 可读写，
  VirtualQuery+ReadProcessMemory，最多2GB），找 qword == base+0x220DE98，before/after 对比
  `b9.new_hit`。无新Hook。
- `dist/Ng4SpawnB9-0.9.0.zip` ZIP SHA256
  `28C2C73C20F6922B7B7161345B787548F89E620E7F8C930FC6F30D2B6FB51299`；DLL SHA256
  `AB4A67F2AB548E270B6B33666EED157C7EDA06D4439BCECD6D0B793192EF3B38`；339344B/911360B。
  构建 PASS、5条spawn AOB唯一、无告警、LoadProbe exit0。文档：
  `文档/阶段B-全内存定位B9-PlayerControlBehavior-说明.md`；证据：
  `研究/证据/NG4-阶段B-B8-实机结果-扫描零命中-2026-12-25.md`。

### 11.21 B9 实机：2GB 截断，hits=0 不能结论；B10 去截断

- B9 pid15580；正常 spawn (new_entity 0x4c5a8b7d000, pl0000 0x4c5a9579800, transform.done)。
  `b9.before` 8485ms scanned=2147545088 hits=0 truncated=1；after 7765ms scanned=2147528704
  hits=0 truncated=1；`b9.done new_hits=0 truncated=1`。2GB 上限被撞到，**不能否证**。
- B10：B5 生成+Transform，只做 **一次 after-only** 全内存扫描，上限 8GB；不做 before；
  命中都记 `b10.new_hit`（before_hits=0）。`dist/Ng4SpawnB10-0.10.0.zip` ZIP SHA256
  `755A67793754529C49D5D0C32050A11BE59496CBFD71D8475D00B14F23F33963`；DLL SHA256
  `E90B4822C675559542954A0BB79C4F6D5290E1BDD56BF4F0E693D0C15097C3C3`；339058B/910336B。
  构建 PASS、5条spawn AOB唯一、无告警、LoadProbe exit0。文档：
  `文档/阶段B-全内存定位B10-去截断-说明.md`；证据：
  `研究/证据/NG4-阶段B-B9-实机结果-扫描2GB截断-2026-12-25.md`。

### 11.22 静态调查 v1：没有证实每角色输入源；update 到不了 InputManager

- eInputAction 注册 0x37A40，共43有效项；0xA1E60 是 `cmp [rcx+0x140],edx` 状态编号比较，
  0x9AC20 是 `[rcx+0x654/0x664/0x674]` 位图检查，均非输入查询。
- InputManager：ctor 0x699FE0（0x5B88B）、工厂 0x69AE40、vtable 0x217C0B8 仅析构槽
  0x69A9F0、类型哈希 0x217C1B0（0x64b96581587fd86b）、更新体 0x69E230 经 0x69A3CA lea
  注册为 callback，0x212E10 挂到 [rsi+0x2f8]/[rsi+0x318]。
- 从 0x571E50 直接 call BFS 深度≤6 共1814函数；0x699000–0x69C000 只命中 vector 扩容
  0x699990（非输入）。无 input/control 真服务字符串。
- 0x561F80 的 0xA15A0→0x8B0C60 是 app::training::TrainingManager（0x21AC7C0），非输入。
- PlayerControlBehavior 的 0xCEA9E0/0xCEAAE0/0xCEAC20/0xCEAFE0/0xCEB2D0 不在 update 可达集。
- 判断：未找到 per-actor 输入对象；A 方案没有上手点、先验降级，B/C 仍需找 input 注入字段。
  下一步追 update 前写入的字段/写者、0x62D460 真入口、Behavior 元数据构造。
  本轮未发包。证据：`研究/证据/NG4-阶段B-静态调查-输入来源与双重处理-v1-2026-12-25.md`。

### 11.23 BFS 修正：合并 MSVC funclet 后 2254 可达；新命中仍是 HUD 提示

- 原 v1 的 1814 BFS 有误：`func_at(site)` 在 funclet 重叠时选了内层 start (如 0x62D46D)，
  应按包含的最外层函数分组。修正：0x571E50 可达 **2254**；0x62D460 有39个call site、可达99。
- 0x571E50→0x5FA120→0xE32C70→…→0xEE2A90→0xEE61B0→0x69BA40 看似输入，实际 `0xE30440`
  的 type string 0x21C3090 = **app::ui::hud::HudManager**；[BTN_JUMP]等是 HUD 按钮提示。
- 修正后 0x699000–0x69C000 命中6个: 0x6996B0(24B结构拷贝)、0x699990(vector)、0x69BF80(vector)、
  0x69BA40/0x69BC30/0x69BDD0 HUD helper。均非 InputManager
  0x699FE0/0x69AE40/0x69E230。2254可达的 input/control 字符串只剩 Input_Sign、itemTransactionId。
- PlayerControlBehavior helpers仍不在可达集。结论不变：未找到 per-actor 输入入口；下一步追
  字段写者。已修正文档。

### 11.24 静态调查 Round 2：全局引用面，无输入单例；A 无抓手

- 0x571E50 全43个 RIP 全局引用均为字符串/常量/服务ID（0x2927290/0x2927F40/0x2928298等），
  没有直接可读的全局输入状态。
- 全二进制 input/controller 字符串额外有 UserInputHandleManager、InputConfig、UserConfig、
  GamePadButton、GameControlManager::update、GameControlFlagEvent::preUpdate、
  HelpAyaneController::update 等，但均不在 update 可达集，未证明与输入连接。
- 当前静态判定：未找到 per-actor 输入源或 owner/flag；A 无已证实抓手，C 缺输入注入点；
  双重处理缺静态链。下一轮若继续，优先查 GameControlManager / GameControlFlagEvent 的
  权限链和 help NPC 控制（不是内存扫描）。

### 11.25 原生 NPC 静态调查 v1：NpcSpawnerComponent vtable 与 BehaviorNpcMassProduct 结构

- `NpcSpawnerComponent` vtable **0x2150498**（getter 0x504100，对象大小0x580）。slot12
  0x5043B0 **不是 spawn**：解析 `NpcCharacterDataManager`（0x214DCF0）→ CharacterSet index
  [this+0x2B0] → 找 `BehaviorNpcMassProduct`（0x214CD80）→ `0x4E88A0→0x4EEF10`
  把 `[this+0x570]` 写到 `BehaviorNpcMassProductImpl+0x98C`（纯参数赋值）。
- `BehaviorNpcMassProduct` wrapper vtable0x214CC98；Impl vtable **0x214D730**（81槽），
  slot2 updatePhotoMode 0x4EF0C0，slot6 update **0x4EF770**。
- 从0x4EF770 BFS 1543函数；从全Impl vtable槽并集1933函数：不到 0x4E8BD0/0x4E9400/
  0x12DA2B0/0x12DA490；仅到 sound alloc 0x12DA1C0→0x12DA350。无 spawn 文本。
- HelpNpcSpawner top 0x51F7D0 **0 calls / 0 lea/qword**（u32仅pdata）→该链无静态caller，
  可能是死代码，不作首选。0x9F8970/0x9F9040（均引用 NpcSpawnerComponent，可达747/749）
  也不到任何创建入口。
- 现状：NPC 类结构清楚，但真正 **产生 NPC** 的出口尚未找到；下一轮追
  BehaviorNpcMassProductImpl 的 helper（0x4F15B0/0x4F1220/0x4F0630…）和非 update 虚方法，
  或 0x9F8970/0x9F9040 的 caller。未发包。证据：
  `研究/证据/NG4-原生NPC-静态调查-进度-v1-2026-12-25.md`。

### 11.26 原生 NPC 生成闭环已找到：NpcSpawnerComponent slot3 → 0x12DA2B0

- 从 NpcSpawnerComponent vtable0x2150498 的 slot3 **0x507FC0** 出发，449 可达；链：
  `0x507FC0 → 0x5237F0(NpcManager*,&EntityId) → 0x507780(slot3 component) → 0x502D10 →
  0x502D80 → 0x12DA2B0`。NpcManager: 0x5231A0 类型查找 type0x21529A0。
- 0x5237F0 去重登记 EntityId 到 manager+0xCA0，解析 component（1282840 type0x214E5B0），
  要求 byte[comp+0x301]!=0 → 0x507780。
- 0x507780：gate 0x506380 → 0x502B30(comp+0x110,[comp+0x2B0]) →0x1283240→1283FF0 →
  0x502D10(state=comp+0x110,&id)。0x502D10: 若 state+0x10/0x18 空，则 id写state+0x38；
  `dword[state+0x68]==2` →0x502D80，否则 state+0x34=1待机。
- 0x502D80：ctx=0x12FC170(state+0x38); 0x1271390→0x305280→NpcCharacterDataManager
  (0x214DCF0); r8d=[state+0x30]; 0x50C780(id,&template16) → bool;
  0x12DA2B0(ctx,&template) → 0x1283EB0 → EntityId 写 state+0x10; 0x5029F0/0x1283B20。
- gate 0x506380: manager count [(+0xCC0-+0xCB8)/0x14]==0; 若 comp+0x302==0 还要求
  manager+0xA90==0；还要求 0x51DB90/0x51DAE0(manager+0x120)==0。
- 0x4ECFA8 也有3 builder call 但0 caller/0 refs；0x4E0800(via0x4E1140,vtable0x214B580)
  含 SceneJumpTool_SJEnd，非NPC主线。未发包。证据：
  `研究/证据/NG4-原生NPC-静态调查-进度-v2-2026-12-25.md`。

### 11.27 NPC 原生路线 v3：NpcManager 获取与可实现入口

- `0x1283270(component)` = `0x1283E80(comp+0x10)` → `0x1B80AF0` → `[comp+0xC0]` 上下文，
  与 B5 ctx 都直接交给0x12DA2B0的 ctx（同族；仍需运行日志验证等值）。
- `0x5231A0(ctx)`: 0x305280(ctx)=ctx+0x28→1023760/1023700 type0x21529A0 → [rbx+8]=
  **app::npc::NpcManager***。NpcManager+0xCA0/CA8/CB0 = vector<EntityId>（16B项，登记
  NpcSpawnerComponent 的 EntityId）；0x5237F0 add、0x5239D0 remove；+0xCB8另一20B向量；
  +0x120给51DB90/51DAE0；+0xA90 byte flag；+0xCD0/CD1 lock。
- 实现路线：N1（推荐）用 ctx→NpcManager→遍历+0xCA0→0x1272880(&id,1)→0x1282840(e,0x214E5B0)
  取组件→调 vtable slot3 0x507FC0（原厂完整路径）；N2 只调0x507780；N3 复刻0x502D80模板+builder。
- 权衡初判：N1 最贴游戏自身、无 fake player；风险是关卡是否有NpcSpawner、gate是否通过。
  下一测试只需只读 "0x5231A0(ctx) + 向量 + 组件字段 + EntityId" 日志，不必造大包。

### 11.28 N1 原型实现（0.11.0，未实机）

- 默认：0x504750 Base ctor: word[comp+0x300]=0x100 → b301=1; byte[comp+0x302]=0;
  state(comp+0x110)+0x30=-1, +0x68=0, +0x34=0。
- 0x502B30(state,id): 验 CharacterSet id（0x50C740(id)!=-1/ differs）→
  0x5029B0(state+0x68,1) → 写 +0x30 → 0x50C8A0(... callback 0x502AA0) 异步加载。
  0x502AA0: 置 state+0x68=2; 若 pending(state+0x34) → 0x502D80 → 0x12DA2B0。
  0x507760(comp)=jmp 0x502B30(comp+0x110,[comp+0x2B0])。已登记 id 调 0x5237F0 去重直接return。
- 新包 `dist/Ng4SpawnN1-0.11.0.zip` (338570B, ZIP SHA256
  `1486CB406D2D67C63FEB0434B6386F048DDA357898A5530858E0F64662E745DE`, DLL
  `ECD8840079F07E1C00BCDBDE03D1BC6F0E1BB742B7F40BDDD14A55CDB4F7D5B7`, 909824B)；
  源 `src/Ng4SpawnN1`, log `ng4-spawn-n1.log`。构建 PASS main14 aux3, 无警告, LoadProbe exit0。
  流程：B5触发→ctx=0xf17ea0(PM)→mgr=0x5231a0(ctx)→读mgr+0xCA0 vec→1272880→1282840→comp→
  gate 0x506380 + 字段 log→挑 gate&&b301→0x507780+0x507760→n1.watch(state68/state10)。
  不直接调用0x12DA2B0，不写PM，不写gate位。未实机。
  文档 `文档/阶段C-原生NPC-N1原型说明.md`；证据 `研究/证据/NG4-阶段C-N1-实现-原生NPC-2026-12-25.md`。


### 11.29 N1 0.11.0 实机崩溃→ctx 根因→N1b 0.11.1 修正

- 0.11.0 (pid2044) 进关卡到触发成功: spawn.arm→spawn.trigger call1320→n1.begin→
  n1.context ctx=0x50be0380780 ctx_ok=1→exception c0000005 rip_rva=0x1023776
  last_stage=60(spawn.context). 用户：加载最后阶段卡死闪退。
- 0x1023760 是hash表查找（读 [rcx+0x30]/+8/+0x18，写结果bucket [rdx+8]）；
  B5 的 0xf17ea0(PM) 是 builder用 scene ctx（Struct），**不是** 0x5231A0 要的 service table ctx。
- 正确 ctx: 0x1283270(comp) = Base component 0x1281360/1B7AF20 的 owner链:
  add rcx,0x10→[comp+0x18]=owner Entity*→+0x10→[Entity+0xB0].
  BehaviorComponent/NpcSpawnerComponent共用基类0x1281360。N1b从 current_entity+0xB0 读
  作为ctx，并调0x1283270(behavior) crosscheck (match=1)。
- 新增：`src/Ng4SpawnN1b`, `ng4-spawn-n1b`, log`ng4-spawn-n1b.log`, zip
  `Ng4SpawnN1b-0.11.1.zip` 338701B ZIP SHA256
  `FA04889A3C9049FDA720D5922F539450AB34D9A22BD432E8B52BE6894504E0E7`, DLL SHA256
  `4CFA76E2AC61AF88F228D84A37A6C193589FD7F22F25580A061A94E0C76FC3AB` 910336B.
  编译 PASS main14 aux3,无警告,LoadProbe exit0。旧0.11.0勿用。未测试N1b。
  证据 `研究/证据/NG4-阶段C-N1-实机结果-加载期崩溃-2026-12-25.md`,
  文档 `文档/阶段C-原生NPC-N1b修正版说明.md`。


### 11.30 N1b 实机：ctx 成功，list count=1 gate=1 b301=0→未触发；N1c 放宽 b301

- N1b (0.11.1 pid8868) 日志：n1.context behavior=0x5836c7d9e80
  ctx_behavior=0x58324071600 ctx_entity_b0=same match=1 ctx_ok=1；
  n1.manager=0x5835dfd1c00 readable=1；n1.list count=1 vec_ok=1。
  candidate comp=0x58460154c00 entity=0x58460247400 id qword0x58342d40000 token0x010124a8：
  b300=0 b301=0 b302=0 charset=0x42 charset2=5 state68=0 state_csid=ffffffff pending=0
  gate=1 state_id=0。→ n1.none reason=no_eligible_spawner（没调0x507780，未触发）。
- 用户完整打完第一关：本应出现濑织模型处无模型、有碰撞。N1b未调用生成、无exception;
  gate只读+成对锁、1272880纯解析、1282840纯lookup→不能归因于N1b触发。
- `.text` 扫描811万指令: comp+0x301 唯一读者 0x5238E3 (0x5237F0的登记自动触发分支)；
  0x507780不检查b301，只检查gate(此candidate gate=1)。charset 0x42已设定/state68=0 →
  N1c选择条件改 gate==1（取消b301要求），调0x507780+0x507760。
- N1c: `src/Ng4SpawnN1c`,id`ng4-spawn-n1c`,0.11.2,log`ng4-spawn-n1c.log`,
  zip`Ng4SpawnN1c-0.11.2.zip` 338671B ZIP SHA256
  `5EAF3461B9B76B397E55E66F8EFE1E67983F02A6DC4DD342F476A5C998AE781A`，DLL SHA256
  `F5C8898B1AF7DCC27BD6891E46FA0F5C78CDFC3C8519C0831E0F0E520891D384` 910336B。
  PASS main14aux3 无警告 LoadProbe exit0。未实机。
  证据`研究/证据/NG4-阶段C-N1b-实机结果-ctx成功-gate通过但b301零-2026-12-25.md`。


### 11.31 N1c 实机：原生生成状态机跑通，state10 EntityId 出现2–4秒后被清

- N1c 0.11.2 (pid29304) log: ctx match=1 manager readable=1 count=1 candidate gate=1 b301=0;
  n1.chosen→n1.triggered state68=1 csid=5 pending=1→watch state68=2
  state10=0x46888c5fc00 token=0x01010ef2 (call1920/2040)→call2160 state10=0.
  ⇒ 0x507780→0x502B30+0x50C8A0→0x502AA0→0x502D80→0x12DA2B0 成功执行。无exception。
- 用户没看到八云旁新NPC（未查整个地图/濑织处）。state10清零静态对应 0x502D80 注册的
  callback 0x502AF0 →0xB6DAA0（清零16B EntityId），由0x1283B10(newEntity,state+0xE8)注册；
  属结束/清理类事件。
- 0x502D80可达293函数中没有 0x1273990/0x1273930/0x1272b70/0x1276040/0x1275f60；
  builder之后无Transform setter。与B5新Entity默认0 position同形；怀疑生成在默认位置(远处/0)
  导致未见，随后被清。待下一轮静态确认模板transform+设计带位置日志。
- 证据 `研究/证据/NG4-阶段C-N1c-实机结果-实体生成后被清-2026-12-25.md`。本轮未发新包。


### 11.32 N1d（0.11.3）：静态确认 builder/0x502D80 无 Transform setter，加 NPC Transform 探测+复制

- 0x50C780 via 0x50D180→0x718A70→0x79E9C0→0x6B6B20 gives 16B opaque handle from CharacterData
  (fallback0x21914C0 zero16); non-positional.
- 0x12DA2B0 reachable 279 funcs no 0x1273990/0x1273930/0x1272b70/0x1276040/0x1275f60;
  0x502D80 reachable 293 same. 0x1284070 = add0x10→[rcx+0x740]=[Entity+0x750] generic aux,
  no type guard. ⇒ likely NPC at default zero pos and gets cleared.
- N1d = N1c + on first n1.watch state10!=0: 0x1272880(&state10) → Entity*, log vtable_rva,
  aux=B5AuxFromEntity(entity), dst_state=B3TransformStateFromBehavior(aux),
  player_state/spawner_state same; log pos bits; if dst&player valid, copy player pos/rot to
  aux+0x110 via 0x1273990/0x1273930 (B5-proven), log after.
- `dist/Ng4SpawnN1d-0.11.3.zip` 340029B ZIP SHA256
  `EC338B5B5B809B751DE6C205069D5D34A64645B035B5F945F2CAD2901F94510F`, DLL SHA256
  `38148655A9076627246690360D8C9D8C8E99961A0871A00B11287976585ED14A` 914432B.
  source `src/Ng4SpawnN1d`, id `ng4-spawn-n1d`, log `ng4-spawn-n1d.log`.
  PASS main14aux3,无warning,LoadProbe exit0。未实机。文档 `文档/阶段C-原生NPC-N1d说明.md`.


### 11.33 N1d 后静态：+0x318 event 的候选与 state10 清0语义未定（非死亡定论）

- 0x1283b10→0x1b7f260: 写 entity+0x318 订阅表；0x1283b20→0x1b7f2c0: 写 entity+0x2b8。
- 扫 0x1b7xxxx 中 +0x318 的读者：0x1b806c0（置 entity+0x748 bit0x40 后 4ed680(entity+0x318,[entity])，
  像单次就绪触发；0 direct caller）、0x1b8a170（被0x12948f0调用，字符串 Entity Status Update 等，
  像每帧status/time分发）、0x1b8fd60（同0x12948f0调用，Begin Update Transform等）。
- 因此 0x502AF0→0xB6DAA0(state+0x10=0) 未必是 death；也可能是“EntityId已交给场景/消费完”的
  cleanup（state68 清0后仍=2）。不可断言死亡。等N1d日志判断。
- 无需再改包；N1d 0.11.3 已备好。


### 11.34 N1d 实机成功：原生 NPC「太兰」生成，复制玩家 Transform 后出现在八云出生点旁

- N1d 0.11.3 pid10848 log（120204B/480行，18:48:30–18:49:40）：
  ctx match=1、manager/list count=1、candidate gate=1 charset=0x42 b301=0；
  trigger后state68=1→2 csid=5 pending=0；watch call2400 state10=0x3db36c8f100 token0x01010ef2。
  n1.spawned entity=0x3db619c0000 vtable_rva=0x22e1e40; aux=0x3db619d2700
  dst_state=0x3db61914500 dst_ok=1; player_state/player_ok=1; spawner_state=1。
  before NPC pos_bits == spawner pos_bits (c195912e,4120cc96,4338631b,3f800000)
  ⇒ 生成点在 NpcSpawner 处，不是零坐标。
  0x1273990/0x1273930 复制player pos/rot→npc after bits与player一致；
  state10 之后12个watch(到call3720/18:49:38)一直非0（N1c时2–4秒就清）。
- 用户附截图并确认「成功把这张地图的NPC 太兰生成了出来，就生成在八云的出生点旁」。
  ⇒ N1d 实机成功，第一条完整可用原生NPC生成路径：NpcManager→NpcSpawnerComponent→0x507780/
  0x507760→0x502B30/0x50C8A0→0x502AA0→0x502D80→0x12DA2B0→Transform复制。
- 未来静态：查太兰的 CharacterSet(0x42 / csid5) NPC behavior、AI/友敌、控制入口，考虑做
  companion/co-op。证据 `研究/证据/NG4-阶段C-N1d-实机成功-太兰-2026-12-25.md`。


### 11.35 玩家系统静态地图 v0.1：PlayerManager 单实例字段表、Pl0000Impl 量表归属

- 新文档 `研究/证据/NG4-玩家系统静态地图-v1-2026-12-25.md`（草稿v0.1）。
- PM：主体0x2600字节；0x625B80 wrapper→0x6268F0 ctor；唯一caller链 0x964290→0x625B80→0x6268F0，
  说明单实例。0x62BE30 注册 callable update 0x62D460（260ins）；尾调0x62DC10/jmp0x62D8C0。
- PM update字段语义（已证）: +0x20 active, +0x21 hasValidPlayer, +0x22 one-shot,
  +0x14A0 float4 position/delta, +0x14B0/4/8 three float look, +0x14BC mode0..6,
  +0x14C0, +0x2238 EntityId current player, +0x2248 second EntityId, +0x2260, +0x2264/68 type,
  +0x2274/78 cache, +0x237C/2380/2388..238F switch/pending, +0x25E8 mode6 EntityId, +0x25FA.
  构造初始化63个字段/子对象；详见文档。
- 量表：0x55F120（caller0x5707D0）用0x56B9E0(Pl0000Impl, key)写 BLOOD_GAUGE_* → this+0x80B4/
  0x80B8/0x80C4；0x561F80 由 Pl0000Impl::update(0x571E50)直接call site0x571EAB，读写
  this+0x8100/0x8104/0x8190/8194 → 量表是 Pl0000Impl per-instance 字段。
- 未证：HP字段、资源/装备/金钱/升级 owner（PlayerStatusManager名只在反射字符串0x216F6CD，
  找不到code ref）、输入/相机、PM +0x598 etc大块语义。
