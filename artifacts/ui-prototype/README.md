# C 阶段 UI 原型截图（真实 GDI 渲染）

生成日期：2026-12-24。由独立测试宿主 `Ng4Coop.DevHost.exe --snapshot` 用与 Win32 窗口相同的 `CoopOverlay::Render` 绘制到 DIB 后保存 BMP，再原样转 PNG；不是手绘效果图，也没有启动真实游戏。顶部 “C · UI 原型 · 本地模拟” 标识始终可见，说明它还没有接入 Steam 或原版菜单。

| 文件 | 状态 | 画面重点 |
|---|---|---|
| [01-home.png](01-home.png) | 离线首页 | 不改主菜单，只按 Insert 开关的面板；房主权威 / 不锁单人 / 原档隔离 |
| [02-waiting-room-ready.png](02-waiting-room-ready.png) | 等待房间，全员 READY | 玩家行（房主/好友/READY）、房间操作按钮、三种模式选择 |
| [03-story-save-select.png](03-story-save-select.png) | 剧情选档 | 全员选角完成后，由房主选择新游戏 / 继续 / 房主存档槽 |
| [04-challenge-character-preset.png](04-challenge-character-preset.png) | 挑战前联机选角 | 八云/隼龙/绫音/濑织四卡，全部选好才出现“进入出击设置” |
| [05-sortie-waiting-confirm.png](05-sortie-waiting-confirm.png) | 出击设置 · 配装确认 1/2 | 操控角色已锁、疯狂模式仅房主、更改装备可编辑、开始出击被禁用 |
| [06-cutscene-host-controls.png](06-cutscene-host-controls.png) | 入场过场就绪 2/2 | 只有房主有“跳过过场 / 自然看完”，客人只看到状态 |
| [07-world-gate-waiting.png](07-world-gate-waiting.png) | 世界入场门 | 主机已暂停/已同步，模拟好友只到“已暂停·待同步”，GO 不可用 |
| [08-in-game.png](08-in-game.png) | 进入游戏 | 全员同步完成后 GO 生效，显示 C 阶段结束与下一阶段说明 |

对应的实际窗口操作冒烟日志在 `artifacts/gates/ui-smoke/ng4coop-dev.log`：通过真实 Win32 消息点击“创建房间 → 准备 → F1/F2 模拟好友 → 剧情 → 选角 → 选档 → 过场 → 跳过 → 世界门 → GO”，最后 `ui.smoke.result PASS`。自动按键注入曾因窗口不在前台失败；**用户已于 17:48–17:49 在独立 DevHost 的真实窗口中确认按 Insert 可正常呼出/关闭**（日志：`dist/Ng4Coop-0.1.0-ABC/tools/Ng4Coop/ng4coop-dev.log`）。真实游戏进程内的 Insert 还未测试。
