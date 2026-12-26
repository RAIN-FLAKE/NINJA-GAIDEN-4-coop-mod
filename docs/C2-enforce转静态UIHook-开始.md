# C2-enforce 转静态 UI Hook（开始）

> 2026-12-24 20:5x。用户决定不再把“日志检测后发 Backspace”当最终方案，改走 Playable Ayane 一类直接改原版 UI 行为的路。

## 已做

- 旧的按键注入守卫默认关闭：`NG4COOP_LEGACY_INPUT_GUARD=1` 或 `Ng4Coop\legacy-guard.flag` 才启用；不再影响正常对局。
- 启动日志写 `c2.enforce.mode=static-probe legacy_input_guard=0`。
- C2-read/crosscheck/gate dry-run 日志保留，用来做 Hook 前后验证。

## 下一步（UI Hook 探针）

1. 静态：在项目内 .org 副本找 `CharacterSelectMenuManager` / `CharacterSelectBackground::stateDecide` / `ChallengeMissionMenu` / `SaveLoadMenu` / `cMenu0010` 等候选的代码引用、虚表/回调/状态字段。
2. 运行时：WINMM 读取主模块基址，用 .org 的候选 RVA 做只读模式校验；没有命中/没验证前绝不写内存。
3. 先只读探测“更改角色”界面对象的生命周期，再找它的“确定/返回”回调；然后在 Flow=SortieSetup 时让“操控角色”的确认被拒绝，而“更改装备”仍可进入。
4. 每个 Hook 做原始字节备份和开关（可关闭恢复）。

当前构建：ZIP 416,157 B，SHA-256 `CD90E9C4E30B37F0E90C77EFC67C8458724D68AE408A2A8012FA4AF860F16D37`；WINMM 1,078,272 B，`4AFD3BE4257278BF7E2522FBC03E6F2914D90B7B9F27CB9CAE3850D1CBA3C30E`。
