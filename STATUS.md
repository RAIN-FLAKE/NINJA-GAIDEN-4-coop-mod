# STATUS — 进度快照 / 2026-12-26

> 状态：**研究原型，不是可发布的联机 mod**。当前主要目标：修好 X11 的吃药菜单 UI 问题。
> 本文件中文为主；英文摘要见 README.md。

## 一句话

单机里已能造出第二个可操控角色（P2）并把输入拆开（X11 0.22.0）；**真正的网络联机仍未实现**，且 X11 的吃药菜单 UI 有约 1 秒后消失的已知副作用。

## 已完成（摘要）

- **A · WINMM 受管入口** + LoadProbe 等自测通过；旧包真机能启动到标题画面、Insert 面板可显示。
- **B2 · 真实 Steam 好友房** 接入 WINMM 面板（创建/加入/邀请/成员/Ready）；独立 Steam 自测通过；**两机或第二账号未验证；P2P 未接入**。
- **C · Insert 面板 + FlowDirector 状态机**：206 项断言过；DevHost 8 状态可走通。
- **P2 克隆探针（X1→X11）**：
  - X1 0.12.0 — 关卡内克隆八云成功，HP 1/1，input owner=0
  - X6 0.17.1 — binder 成功，HP 4000/4000
  - X8 0.19.0 — hook 0x6AFD70，清 P2 [0x48]+[0x60] flags，攻击/跳跃/武器断，移动仍同步
  - X9 0.20.0 — 再清 vec1+vec2 analog → **完整独立输入**
  - X10 0.21.0 — 只清 vec1（0x78/0x80/0x84），独立输入保持
  - **X11 0.22.0（最新）** — X10 基础上去掉 `[0x60]` 上帧copy的清零，保留 flags+vec1 → 独立输入保持；**菜单 UI 副作用仍在**
  - 最新哈希：ZIP SHA256 `B10AE518…4214`（349,166 B）；WINMM.dll SHA256 `C1A4A19B…0F97`（936,448 B）

## 已知问题 1：吃药菜单 UI 约 1 秒消失（重点）

现象：按住左 Alt → 世界进入慢动作、菜单 UI 出现（~250ms 可见）→ 约 1050ms 菜单 UI 消失、但慢动作仍在；仍可用方向选药 → 不是 state 结束，是 UI 不见了。

### 2026-12-26 实机 CE 发现（地址来自该次 session，重启后 ASLR 会变）

- 该次 base=0x7FF692D90000；p1impl=0x45D7E7EC010，p2impl=0x45D7CA9C010，p2table=0x45D7CA9D0D8。
- p2 `[0x48]`=0x45D7CEA5E00（63×24），p2 `[0x60]`=0x45D7CEA6400（63×24）。
- 在 p2 0x60 buffer 读断点 → 547/240 hits **全部 RIP=0x7FF69343FEAB**（0x6AFEAB 的 vmovsd，writer 自己）；**没有外部 reader**（覆盖 entry0 前8字节；若只读特定 entry 可能漏，但遍历读者应该会撞）。
- 在 E3A080（No_Access 显示函数）下执行断点 → **0 hit**（菜单期间）。→ “No_Access 菜单锁”旧线索放下。
- HudManager 抓到 =0x45D65872800（0x60B720 时 RAX）。
  - +0x718 = 0x45D882D2000（obj1，vtable RVA 0x222EBA8，与 app::ui::hud::ItemSelect 字符串同区）
  - +0x720 = 0x45D88313000（obj2，vtable RVA 0x2230E58）
  - +0x4F8 = 0x45D2C071400（共享 Context）
  - +0x700 = 0x45D88266F00
- **可见性对照（精确）**：t=0（普通）→t=250ms（可见）→t=1050ms（消失）：
  - obj1 +0x1c：0 → **3** → **0**；obj1 +0x60 dword：0→**0x10000**（byte+0x62=1）→0
  - obj2 +0x1c：0 → 3 → **5**（仍 active）；obj2 +0x60：0 → 0x10000 → **0x10000**
  - HudManager +0x1818：0x40000003→0x40000002→0x40000001；+0x182c：3→5→5；+0x398 像时间值
  - obj700：无变化
- 写回实验（**都无效**）：
  - 1050ms 时写 obj1 +0x1c=3 且 +0x62=1 → 截图仍无菜单（背景糊/HUD正常）
  - 写 HudManager+0x1818=2 → 仍无菜单
  - 结论：这些是伴随值/状态枚举，不是充分 gate。**之后已恢复原值。**
- 静态：0xDC4911 有 `mov [rdi+0x1c],2`（Open 函数条件：`[rcx+0x18]==0 && [rcx+0x19]==0`，call 0x12FA5E0 非空→设2/59=bl/62=1→call0x95540 等）；同区状态常量包括 0xDC5576→3、0xDC5943→7、0xDC595D→5、0xDC5B54→0 等 → **+0x1c 是 0/1/2/3/4/5/6/7 的状态机枚举**。
- ⚠️ **后果**：上述内存写入实验后游戏卡死，随后闪退。已暂停自主操作（goal paused）。**不要在没有准备的情况下重放这些写内存操作。**

## 已知问题 2：其它

- 0x608730 被 Playable Ayane 的 DINPUT8 完整替换（0x16BF60）→ 绝不能 hook 0x608730（X2–X5 崩溃）
- LockOnManager 是全局单例（无 per-player）→ 锁敌未解
- 死亡 slot19 等 gate 未完全闭
- Playable Ayane：新增两名可玩角色（Ayane/Seori）→ 目标四人联机角色不重复；全兼容未验证。**2026-12-26 时间戳：Seori 还不算正式可玩**——目前靠自制 Seori Mode Unlocker 0.1.0 proto 绕过限制，非作者官方。详见 THIRD_PARTY_NOTICES.md

## 下一步（static only，除非用户同意再动 live）

1. 读 0xDC55xx–0xDC5Bxx 状态机（3→7/5、3→0 的分支）找 1 秒后把 obj1 1c 清零的条件/来源。
2. 把这个条件与 X11 清 P2 flags（0x48 / vec1）的副作用对上；设计只清必要项的修复。
3. 编译 X12 → 实机验证（保留独立输入 + 菜单恢复），再收尾 lockon/death/Playable Ayane。
4. 更远：Steam P2P 同步、存档隔离、战斗同步。

## 关键文档入口

- `docs/阶段C-P2探针X11-说明.md` — 最新探针
- `docs/实机CE调查-2026-12-26.md` — 本次 CE 调查详细记录
- `docs/阶段D-静态终局交接-v3-2026-12-25.md` — 静态终局
- `evidence/NG4-玩家系统静态地图-v1-2026-12-25.md` — 静态地图（§150 起为 CE 实测）
- `notes/经验.md` / `notes/记忆.md` / `notes/工作日志.md`
