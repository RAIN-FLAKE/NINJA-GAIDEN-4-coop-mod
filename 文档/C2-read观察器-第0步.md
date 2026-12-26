# C2-read 第 0 步：原版诊断日志的只读跟随

> 2026-12-24 19:25。**这不是完整 C2**。本轮只加了只读观察器，没有任何原版菜单 Hook、锁定或输入拦截。

## 这轮真的加了什么

- 新类 `C2Observer`（`c2_observer.cpp`）由 WINMM worker 每 ~300ms 调一次，只 tail `游戏目录\DINPUT8.log` 的**新增字节**。
- 识别并逐行写入 `Ng4Coop\ng4coop.log`，前缀 `c2.observe.*`：
  - `title_probe` ← `Campaign title probe state=... next=... phase=...`
  - `selector_confirmation` ← `selector confirmation phase=... index=...`
  - `campaign_picker` ← `Campaign picker ...`
  - `campaign_launch` ← `Campaign launch resumed ...`
  - `campaign_selection_cleared` ← `Campaign selection cleared ...`
  - `training_state` ← `Training state ...`
- 不 Hook 游戏、不读写游戏内存、不修改任何菜单，不注入输入；如果 Playable/Seori helper 没写这个日志，只会在自己的 log 里记一条 `c2.observe.waiting`，不会影响游戏。
- 文件不存在/变小时有保护；每次最多追 1MiB 新字节；不完整的行最多留 8KiB。第一次启动从当前文件尾开始，不回放旧日志。

## 验证

- `tests/native/c2_observer_test.exe`（fake DINPUT8.log）：`c2_observer_started=1 observed=4`，识别了 title_probe / selector_confirmation / campaign_picker / training_state，忽略无关行；exit 0。产物在 `artifacts/gates/c2-read/observer-test/`。
- 加入 C2Observer 后重建并复跑：Flow **206/206**、LoadProbe AutoShow+Esc 通过、closure=32 通过；LoadProbe 在没有 DINPUT8.log 时正确记 `c2.observe.waiting` 而不崩。
- 真实游戏里的新增 `c2.observe.*` 日志**还未读到**（没有启动真实游戏；用户还没应用此版）。

## 边界（还没做）

- 还没有从这些原始字段得到完整“当前界面/阶段”判定：这些行来自现有 Playable/Seori helper，不是游戏引擎固定 API；缺少挑战类型/选档/选关/出击设置的可靠信号。
- **C2-enforce 仍未开始**：原版菜单没有锁定/放行，`FlowDirector.PermissionsFor` 还是 UI 规则；也还没有任何真正的游戏菜单 Hook。
- 本层只是为后续 read→enforce 提供真实、免费、只读的遥测起点；不能用它冒充 C2 已完成。

## 构建哈希（在 B2 1214 版之后）

- ZIP: 400,216 B，SHA-256 `03C6E37BF4B02CC7E0C3A4C647E62478AD2A490E7892C49C9FFD0EA82FC37D70`
- WINMM: 1,042,432 B，SHA-256 `7D8B653613A0241D3701E7350D9A1FF7BAE1ACCFBC031323A7DC390AACADDA25`

已请管理器会话将 catalog/library 从 1214 版替换为这一 03C6 版（仍未写游戏/未 apply）。

### 19:28 增量：最新观测 + selector 交叉校验

- `C2Observer` 现在保存 `LastKind` / `LastLine`；WINMM 收到 `selector confirmation` 时写入只读 `c2.crosscheck ... phase=<FlowDirector phase> in_room=0/1 expected=0/1`。`expected=1` 仅当当前 Flow 阶段是 `StoryCharacterSelect` 或 `CharacterPreset`；这是**对账日志**，不改任何状态、不拦输入。
- fake 日志测试加 `LastKind == TrainingState` / LastLine 断言，通过（observed=4）。Flow 仍 206。
- 最新包：ZIP 400,818 B，SHA-256 `FB96D78AED78F3E8D08BF82D8437C8314B3D3D86D572FF38B5AE9C54A0CDE124`；WINMM 1,043,456 B，SHA-256 `8B8BB72B2E4366A0B38BBE56F0D716AEBAFFBDFE2654DEAFC5F6610831B91B82`。已请管理器会话把 catalog 03C6→FB96。

### 19:31 增量：真实选角确认 → Flow 联动桥（仍非 enforce）

- `CoopOverlay::ApplyObservedSelector(index)`：只有 `Flow.InRoom()` 且阶段为 `StoryCharacterSelect` / `CharacterPreset` 时才接受 `selector confirmation ... index=N`；把 N→`kCharacters[N].id` 交给与面板按钮相同的路径（有 Steam backend 时走 `backend_->LocalChooseCharacter`，客人也会通过 lobby member data 交给房主）。
- WINMM 的 `c2.crosscheck ...` 日志现在带 `index=... applied=0/1`。其他阶段/离线时只记 `expected=0 applied=0`，**不改变任何 Flow 或游戏状态**。
- 这开始把真实原版选角的只读信号接到房间流程；**仍没有 Hook、没有输入拦截、没有锁原版菜单**。挑战类型/选档/选关/出击设置仍未覆盖。
- 最新包：ZIP 401,915 B，SHA-256 `D159B632527A5478CBBDD1D020467B42B940D8549777142C622829B6A8B74760`；WINMM 1,046,528 B，SHA-256 `F8C887651654E63B075E1854CB09F1D611730C40210D9D32E7934F17661441E5`。
