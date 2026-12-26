# 游戏启动失败诊断：WINMM 代理导出集合不完整

诊断时间：2026-12-24 18:08–18:19（Asia/Hong_Kong）

## 结论

真机连续暴露出**同一类的两轮问题**：我们的 `WINMM.dll` 代理只转发自己以为需要的函数，但游戏实际加载的模块对 WINMM 的导入更多。Windows 在解析某个模块的导入表时找不到导出，就会拒绝加载该模块，随后游戏在初始化阶段停止。

1. **第一轮（18:08，游戏 2–3 秒即退）**：缺 `PlaySoundW`，需要它的是游戏静态导入的 ReShade `dxgi.dll`。
2. **第二轮（18:16，弹出 `SteamAPI Initialize Error`）**：补上 `PlaySoundW` 后游戏成功进入自身初始化并写出 `WINMM` / `DINPUT8` / `ReShade` 日志，但 `steamclient64.dll` 也静态导入 16 个 WINMM 函数，其中还有 14 个没导出。游戏加载 `steamclient64.dll` 失败，于是报“Failed to load module”。

**两轮都不是文件不存在或损坏：文件都在；根因是导出表范围假设过窄。** 最终修复改为一次性导出并转发游戏启动链及 Steam 客户端所需的完整集合（共 39 个导出），并用真正链接这些导入的探针做闭包验证。

---

## 第一轮：`dxgi.dll` 缺 `PlaySoundW`（18:08）

### 现场证据

- 18:08:16 管理器应用成功：新增第一版 `WINMM.dll`（SHA-256 `6030aa65…09bc`，974,336 B），applied 109 项。
- Steam `content_log.txt`：`18:08:24 App Running` → `18:08:26` 结束；`18:08:32` 再次启动 → `18:08:35` 结束。两次都只存活 2–3 秒。
- 游戏目录的 `DINPUT8.log`、`ReShade.log` 仍是 16:25 旧文件；没有 `Ng4Coop/ng4coop.log`；Windows Application 日志无运行期崩溃事件，符合 Windows loader 解析导入失败。
- `pefile` 只读扫描游戏目录全部 EXE/DLL 并与代理导出比对：
  - `NINJAGAIDEN4-Steam.exe` → WINMM：`timeBeginPeriod`, `timeEndPeriod`, `timeGetDevCaps` — 已有。
  - **`dxgi.dll`（ReShade，5,223,424 B）→ WINMM：`PlaySoundW` — 缺失。**
  - `DirectStorage\dstoragecore.dll` → WINMM：`timeBeginPeriod`, `timeEndPeriod` — 已有。
- 游戏主程序 import table 静态包含 `dxgi.dll` 及其 `CreateDXGIFactory2` 等，因此 dxgi 的导入解析失败会直接导致游戏打不开。

### 第一轮修复

- `winmm_proxy.cpp` 增加 `PlaySoundW` 转发系统 `System32\winmm.dll`。
- `tests/native/load_probe.cpp` 加 `PlaySoundW(nullptr, nullptr, 0)` import 与调用验证（仅停止声音，不播放音频）；以后缺这个导出测试程序会直接加载失败。
- 同时修复了 DLL 内 UI 的两个后续隐患：
  - worker 线程原先 `while(!stop) Sleep(50)`，没有消息循环；`CreateWindowEx` 的窗口不会处理 WM_TIMER/WM_PAINT/WM_LBUTTONUP/WM_KEYDOWN。现在 worker 使用 `PeekMessageW` + `TranslateMessage` + `DispatchMessageW` + `MsgWaitForMultipleObjects`，立即创建隐藏 overlay，收到 Insert 后由 30ms timer 的 `PollInsert` 切换。
  - `PollInsert` 原先要求前台窗口等于采样到的 `owner_`；游戏窗口晚出现时 owner 可能为 0。现在接受**同进程**的任意前台窗口，仍拒绝在其它应用前景时误触。
- 证据：`artifacts/gates/winmm-ui-probe/`（`NG4COOP_AUTO_SHOW=1`）：`ui_overlay_visible=1`、`ui_overlay_hidden_after_esc=1`、日志 `overlay.created owner=0` → `overlay.shown` → `overlay.hidden`；`artifacts/gates/a-probe-playsound/` 有/无代理输出一致。

---

## 第二轮：`steamclient64.dll` 的 mixer/wave 导入缺失（18:16）

用户应用 `a4a3…` 版后启动，弹出：

> **SteamAPI Initialize Error** — Failed to load module `C:\Program Files (x86)\Steam\steamclient64.dll`

### 现场证据

- 18:16:46 管理器写入修复版 `a4a3…` 的 `WINMM.dll`（975,360 B），applied 109。
- 18:16:52 游戏目录 `Ng4Coop/ng4coop.log` 生成：
  `winmm.loaded version=0.1.0-probe pid=36808 module=J:\SteamLibrary\steamapps\common\NINJAGAIDEN4`
  → `overlay.created owner=0 size=1040x700`。
- `DINPUT8.log` 更新到 18:16:56、`ReShade.log` 到 18:17:06：说明 `PlaySoundW` 修复生效，游戏及 ReShade/DINPUT 已跨过第一轮 loader 失败。
- Steam `content_log.txt`：App Running 18:16:50 → 18:17:08（18 秒），随后退出。
- `C:\Program Files (x86)\Steam\steamclient64.dll` 存在（29,461,656 B，修改时间 2026-12-22）；不是文件缺失。
- 只读 PE 扫描 `steamclient64.dll` 的 WINMM 导入：**16 个函数**：`timeBeginPeriod`, `timeEndPeriod`（已有），以及 **缺失的 14 个**：
  - mixer：`mixerOpen`, `mixerClose`, `mixerGetID`, `mixerGetDevCapsA`, `mixerGetControlDetailsA`, `mixerGetLineControlsA`, `mixerGetLineInfoA`, `mixerSetControlDetails`
  - wave：`waveInOpen`, `waveInClose`, `waveInMessage`, `waveOutOpen`, `waveOutClose`, `waveOutMessage`。
- 扫描还发现 Steam 媒体/覆盖层模块以后可能加载的函数：`steamwebrtc64.dll` 要 `timeGetTime`/`timeSetEvent`/`timeKillEvent`；`SteamUI.dll` 要 `waveOutGetDevCapsW`；`mss32.dll`/`mss64.dll` 要更多 waveOut/In 函数。已一并提供导出。

### 第二轮修复

- 导出表扩到 **39 个**：完整覆盖游戏 exe、ReShade dxgi、DirectStorage、`steamclient64.dll`、`gameoverlayrenderer64.dll`、Steam UI/WebRTC 及 mss 参考中出现的 WINMM 函数（含全部 mixer 与 waveIn/waveOut，PlaySoundA/W，timeGetDevCaps/GetTime/SetEvent/KillEvent 等）。每个导出都通过 `GetProcAddress(System32\winmm.dll, 同名)` 动态转发；x64 单一调用约定；保持“只转发，不重写行为”。
- 新增 `tests/native/winmm_import_closure_probe.cpp`：**实际在 IAT 里链接** 32 个 WINMM 导入（用打印每个函数地址让优化器不得删除 import），放在新 WINMM 同目录运行 → `EXIT=0, winmm_import_closure=32`。
- `pefile` 对新构建 DLL 比较：新构建 export_count=**39**；游戏+Steam 启动链 needed=**22**，`MISSING []`。
- 既有的 `LoadProbe` 自动显示 UI 仍通过：`timeGetDevCaps=0 min=1 max=1000000 begin=0 end=0 sound=1`；`ui_overlay_visible=1`；`ui_overlay_hidden_after_esc=1`。有/无项目代理的普通 LoadProbe 输出仍完全一致。
- 证据：`artifacts/gates/winmm-import-closure/result.txt`、`artifacts/gates/winmm-ui-probe/`。

---

## 最终产物（18:19 重建）

- [Ng4Coop-0.1.0-ABC.zip](../dist/Ng4Coop-0.1.0-ABC.zip)：370,577 B，SHA-256 `b01ae7ad904fde390c553fef51eadcc297e962dd90df36f8f79bb391797db2d7`
- WINMM.dll：980,992 B，SHA-256 `fc02c6dc49c8a58107767e7e9b4e63b265a0873f1d64b7f4888713828b809f5a`，39 个导出。
- 中间修订 `9fa1…`/`375f…`、`a4a3…`/`bc23…` 都不是最终版；它们是逐次定位过程中产生，catalog 只应引用最终 `b01ae…`。旧库副本保留无害。

## 当前真实状态与下一步

- **18:23:22 管理器会话已把 catalog 的 coop 记录换成 `b01ae…`（库副本同 hash ZIP），18:23:44 保存完最终 state；dist 的 `mods\Ng4Coop-0.1.0-ABC.zip`、README 也已同步。** 游戏目录里仍是上一版 a4a3 的 WINMM `bc23…`（975,360 B），applied 109；安装计划 pendingWrites=1、pendingWriteBytes=980,992、pendingRemovals=0、blockers=0（待更新）。管理器会话没有写游戏。
- 用户下一步：打开 `启动管理器.cmd`，待看到 **待更新 1 项 WINMM.dll（980,992 B）** 后点击“应用更改 · 1 项”，再启动游戏验证。
- 若仍出现新的“Failed to load module/某函数未找到”类错误，继续用同一个方法比对导入表与导出表；不要假定只缺一两个导出。
- 若只想恢复正常游戏：取消勾选 `NG4 Co-op` 并应用，管理器会删除其账本拥有的 `WINMM.dll`，其余 108 项保持。
