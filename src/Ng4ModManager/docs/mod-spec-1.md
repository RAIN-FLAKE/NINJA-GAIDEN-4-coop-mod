# Ng4ModManager Mod Spec 1（`ng4mm-mod/1`）

本规格用于“清单驱动”的模块化 MOD 包。包是一个 ZIP，根部放 `mod.json`。管理器在三个已核实 SHA-256 配方之外，会按本规格识别新包；不符合的包仍显示“未适配”，不会写入任何文件。

## `mod.json`

```json
{
  "spec": "ng4mm-mod/1",
  "id": "seori-mode-unlocker",
  "name": "Seori · 多模式解锁器",
  "version": "0.1.0",
  "author": "…",
  "kind": "seori-mode-unlocker",
  "description": "…",
  "tags": ["解锁器", "Seori"],
  "sortOrder": 45,
  "gameBuild": "22187166",
  "dependencies": [
    { "modId": "playable-ayane", "version": "2.3.2", "reason": "…" }
  ],
  "modules": [
    {
      "id": "dinput8-seori-unlock",
      "type": "supersede-file",
      "description": "…",
      "targetPath": "DINPUT8.dll",
      "sourcePath": "modules/dinput8-seori-unlock/payload/DINPUT8.dll",
      "baseModId": "playable-ayane",
      "baseSha256": "d502495c923f3357382de36624f94f12f00fd0b1fcf2d9bc485ac460c7dcc78b"
    },
    {
      "id": "seori-idle-motionmap",
      "type": "delta-supersede-file",
      "description": "…",
      "targetPath": "Assets/seori_slot.dat",
      "sourcePath": "modules/seori-idle-motionmap/payload/seori-idle-motions.patch.json",
      "baseModId": "playable-ayane",
      "baseSha256": "e7b16c7f2872217df76f335b27feae77211bca6d9a9fb64057aa5ab23b4789e3",
      "resultSha256": "9cf648ef08f29a6f4b4dd86f96d1ab87f88fff035a822b4dc287dd4d3607b46b",
      "resultSize": 278145631
    }
  ]
}
```

约束：

- `spec` 必填且必须为 `ng4mm-mod/1`。
- `id` 使用小写字母、数字、连字符；不能与内置配方 ID 冲突。当前基础版不覆盖同 ID 的另一个已导入版本；更新包时先移除旧记录（保留 desired）再导入新包，然后重新应用。
- `kind` 当前只允许 `seori-mode-unlocker`。
- `gameBuild` 必须为 `22187166`，应用时还会核对当前游戏的主程序 SHA-256。
- `dependencies` 必须声明 `playable-ayane` 的 `2.3.2`；启用计划时，依赖必须在模组目录中存在、版本相同并同时被勾选。
- `modules` 当前支持 1–4 个；id 与 targetPath 不可重复。至少要有 1 个 `supersede-file` 且目标为 `DINPUT8.dll`。
- 所有模块：`sourcePath` 是包内安全相对路径且条目必须存在；`baseModId` 必须为 `playable-ayane`，`baseSha256` 必须是 64 位十六进制。
- `supersede-file` 的 `targetPath` 当前只允许 `DINPUT8.dll`。
- `delta-supersede-file` 的 `targetPath` 当前只允许 `Assets/seori_slot.dat`；必须有 64 位十六进制的 `resultSha256` 和正整数 `resultSize`。
- 旧 `seori-ddx1-costume`（`patch-pack`）服装原型已撤下，不再分发。

## `supersede-file` 模块的语义

- 该模块不是通用文件覆盖：它只能接管依赖 MOD（Playable Ayane 2.3.2）提供的同名 `DINPUT8.dll` 的归属。
- 启用时，规划器在 Playable 的文件列表中跳过被所有解锁器模块接管的路径（当前为 `DINPUT8.dll` 与 `Assets/seori_slot.dat`），改由解锁器的模块提供；账本 `OwnerModId` 记录为解锁器。其它 102 个 Playable 文件仍归 Playable。
- 停用解锁器后，规划器重新用 Playable 原始包里的对应原版文件提供这些路径（`PendingWrites=2`）；无需新补丁槽，也不写 `@patch_image*` 文件。
- DINPUT8 载荷是 `source/dinput8-unlock-patches.json` 声明的定版补丁结果：输入 SHA-256 `d502495c923f3357382de36624f94f12f00fd0b1fcf2d9bc485ac460c7dcc78b`，输出 SHA-256 `b93c8df338ed5db72a318d07a1ce80d10043d5b516c946b50500127374d77675`；14 项补丁共 137 个不同字节，文件长度不变（6,109,184 字节）。其中 F（普通训练不清 g58）、G（phase1 确认回调后放行）、H（更新启动校验中 `seori_slot.dat` 的 SHA 白名单）为训练场/待机修复新增。
- **H 与待机差分必须成对更新**：DINPUT8 在启动时（`0x18012dd30`）分别校验 `seori_slot.csv` 的 SHA-256 `519b8a1f…` 与 `seori_slot.dat` 的 SHA-256 `e7b16c7f…`，结果写入全局 g58；校验失败时日志为 `Playable Seori unavailable; menu character retained`，所有模式都会退回八云，即使 Challenge picker 能点中。H 把 `.dat` 的预期 64 字节 ASCII 字符串改为 `9cf648ef…`；如果以后再次修改待机差分，必须同步改 H 的 `patchedHex`，并重算 DINPUT8 的新输出哈希与 manifest，否则会再次出现全体回退。

## `delta-supersede-file` 模块的语义

- 它接管 `Assets/seori_slot.dat`，但**不把整个 265 MB 的 `.dat` 放进 ZIP**。`sourcePath` 指向一份小型的 `ng4mm.binary-patches/1` JSON：

```json
{
  "schema": "ng4mm.binary-patches/1",
  "basePath": "Assets/seori_slot.dat",
  "baseSha256": "e7b16c7f2872217df76f335b27feae77211bca6d9a9fb64057aa5ab23b4789e3",
  "resultSha256": "9cf648ef08f29a6f4b4dd86f96d1ab87f88fff035a822b4dc287dd4d3607b46b",
  "fileSize": 278145631,
  "patches": [
    { "id": "wp00_idle_lp", "fileOffset": 222210744, "originalHex": "4d7f7cc59e3c5dffbdbcf2c277619a30", "patchedHex": "29fc9267bc00be63a9e4bed4f0b8a902", "target": "6792fc29-63be00bc-d4bee4a9-02a9b8f0" }
  ]
}
```

- 规划时：解锁器清单的 `delta-supersede-file` 目标也要在 Playable ZIP 中存在，`resultSize` 必须等于基线条目长度；计划项 `SourceKind="zip-patch"`，同时记录补丁规格条目（解锁器 zip）与基线 zip 条目（Playable zip）。`SourceKey` 同时包含两者。
- 应用暂存时（在任何写盘之前）：管理器读补丁 JSON → 从 Playable 库 ZIP 解出基线条目并校验 `fileSize`/`baseSha256` → 对暂存副本逐条核对 `originalHex` 再写 `patchedHex`（偏移越界/原字节不匹配都会抛出并整体回滚）→ 重算最终 SHA，必须等于规格的 `resultSha256` 及计划的 `ExpectedResultSha256`。失败不会写入游戏目录。
- 当前包是 `seori_slot.dat` 内的 MotionList `7099056e…`：14 个 `wpXX_idle_lp` 待机 UID 从 `c57c7f4d…`（PL2200 NPC 待机拷贝）改成 Ayane 的 `378f91e2…` MotionList 对应逐武器待机 UID，共 16 字节×14 条（221 个不同字节）。不修改模型、其他动作或其它角色槽。

## `package imports` 与 `mods` 目录

便携发布根目录（含 `Ng4ModManager.exe`、`ng4mm.root`、`mods/` 同级）下，首次启动 `State.Catalog` 为空时会自动扫描 `mods/` 中的 ZIP。已有目录时只按显式导入处理。

## 不在本规格内

- 不执行包内任何脚本、EXE 或批处理；不自动加载 DINPUT8。
- 不接受任意路径覆盖；当前只允许上述 `DINPUT8.dll` 的整文件接管与 `Assets/seori_slot.dat` 的 JSON 差分接管，不是通用文件替换器。
- 不是 NG4MOD v2 二进制协议的实现；保留以后添加 adapter 的空间。
