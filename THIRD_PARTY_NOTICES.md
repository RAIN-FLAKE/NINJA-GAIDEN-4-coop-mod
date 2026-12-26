# Third-party notices / 第三方声明

## Playable Ayane 的价值（重点）与 2026-12-26 的 Seori 现状

**Playable Ayane 为《忍者龙剑传4》新增了两名可玩角色（Ayane 与 Seori）。即便没有新招数，这对联机体验也是明确的正面增强：可以做到四人联机时四名角色都不重复。** 这是本项目把 Playable Ayane 列为最高优先兼容对象的主要原因。

**时间戳 2026-12-26：Seori 还不算正式可玩。** Playable Ayane 2.3.2 本体并未把 Seori 开放为全模式可选；目前的“通用可玩”是本项目维护者**自制**的 `Seori Mode Unlocker 0.1.0 proto`（不是 2023PerfectDark 官方功能）绕过其限制实现的。它依赖 Playable Ayane 2.3.2 + 游戏 build 22187166，只解决选人门槛，不是完整剧情适配（过场/剧情/强制角色段仍可能出错）。原理见 `docs/Seori-Mode-Unlocker-0.1.0-proto-原理与说明.md`；**本仓库不包含**该解锁器的修改版 `DINPUT8.dll` 或 `seori_slot.dat`，因为 Playable Ayane 的 GitHub 快照没有 LICENSE 文件、不能推定可再分发它的衍生文件。

本仓库的 MIT 许可证（[LICENSE](LICENSE)）**仅适用于本仓库原创的源码与文档**。以下内容不属于 MIT 范围，也不随本仓库重新分发（除明确提到的 Valve 运行库外）。

## Playable Ayane Overhaul V2.3.2 — 出处与兼容性 / provenance and compatibility

| 项目 | 内容 |
|---|---|
| 名称 | **Playable Ayane Overhaul V2.3.2**（“Playable Ayane”） |
| 作者 | **2023PerfectDark** |
| Nexus Mods | https://www.nexusmods.com/ninjagaidenfour/mods/79 |
| GitHub Releases | https://github.com/2023PerfectDark/NG4-Playable-Ayane-Releases — tag **v2.3.2** |
| 静态核对时的 GitHub snapshot | `main` @ `62452f8e65396cc4538a563a86b0dd31e18715ed`（2026-12-24 记录） |
| 该仓库许可证 | **没有 LICENSE 文件**（2026-12-24 核对）。因此这里不声明它的许可条款 |
| 本仓库是否分发其文件 | **否。** 未包含 `DINPUT8.dll`、`seori_slot.dat` 或任何 Playable Ayane 资产/代码 |

### 为什么在本项目中特别提到它

- 这个项目的**角色替换 / 可操控第二角色**想法与静态研究方法，参考了社区里已经成型的 Playable Ayane 做法。
- 它是我们做输入隔离时的**真实同装环境**：Playable Ayane 2.3.2（以及 Seori 解锁）随游戏加载。
- 两者**不是同一文件入口**：Playable Ayane 用 `DINPUT8.dll` 放入游戏目录；本项目用独立的 `WINMM.dll` 代理。本仓库不覆盖、不修改它。

### 兼容性事实 / 边界（务必阅读）

1. **不要 hook `0x608730`。** Playable Ayane 的 `DINPUT8.dll` 已经把 RVA `0x608730`（`weapon_input_update`）完整替换成它自己的 `0x16BF60`。我们早期 X2–X5 尝试 hook 它 → 游戏崩溃 → 确认冲突。X6–X11 改用 `0x6AFD70`（不同函数）。
2. Playable Ayane 的 `DINPUT8.dll` 约有 **6,109,184 字节**，只有 12 个导出（`DirectInput8Create` 等 + Ayane 专属 bridge 函数），**没有通用插件注册/加载回调**，也不导入 Steam API → 不能假设“直接挂进它的 DLL”。
3. X11 0.22.0 在 Playable Ayane 2.3.2 + Seori 解锁同装的环境下运行，达到 P2 独立输入；**但这不等于「完全兼容已验证」**。未系统验证：全部菜单流程、死亡/复活、锁敌、长战斗、Seori 所有模式、其它 mod 组合与版本。
4. **Seori 解锁器**（独立项目）声明依赖 Playable Ayane 2.3.2，并涉及 `Assets\seori_slot.dat`。本项目不接管它。
5. 已知的同装基线（本项目对话/证据中记录，仅作历史）：游戏目录 `DINPUT8.dll` 为 Playable Ayane + Seori 修补版副本时 SHA-256 为 `b93c8df338ed5db72a318d07a1ce80d10043d5b516c946b50500127374d77675`。Playable Ayane 原版 2.3.2 包请以作者发布页为准。
6. 角色 Ayane 与《NINJA GAIDEN》的名称/素材权利属于 Koei Tecmo / Team NINJA。本仓库与 2023PerfectDark、Koei Tecmo 无关联，也未获背书。

> 如要再分发/整合 Playable Ayane：请去作者的原发布页下载，不要在本仓库打包它；并自行确认作者的许可。

## Steamworks SDK / Steam

- 项目中包含 Steam 探针/好友房（matchmaking / friends / SteamNetworkingSockets）源码，部分 `dist/` 下附带 **`steam_api64.dll`**（Valve Corporation 的 Steamworks SDK 运行库）。
- 这些文件/接口使用受 **Valve Steamworks SDK 许可**约束（不是 MIT）。Steam 是 Valve Corporation 的商标。若再分发 `steam_api64.dll`，请遵守 Steamworks SDK 条款。

## 游戏 / Game IP

- 《NINJA GAIDEN 4》Steam 版，build 22187166。游戏本体、游戏资源、原始可执行文件的版权属于 Koei Tecmo / Team NINJA 及其授权方。
- 本仓库**不包含游戏本体或游戏原始文件**（`build/`、`交付/`、`逆向/原始文件/` 等未收录）。

## 其它参考（未打包）

- 调研期间参考过的其它仓库（例如 Steam 多人项目、BayonettaArchipelago、RONIN 等）只在原工作区 `参考项目/` 中，**没有收录到本仓库**；它们的许可不等同于本项目。详见 `evidence/` 内的引用记录。
- Cheat Engine / cheatengine-mcp-tcp-bridge 等工具仅作为本地调试工具使用，未收录进本仓库（其各自许可见原项目）。
- 若证据文件里引用了外部链接/文本，仅为研究引用，版权归原作者。

*Last updated: 2026-12-26.*
