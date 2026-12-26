# NG4 阶段 B · B9：生成前后全内存扫描 PlayerControlBehavior

版本 0.9.0（2026-12-25）。

## 背景

B8 已经确认 10 个对象根（new/current 的 Entity、Pl0000 wrapper、Impl、BehaviorComponent、
aux）全部扫完、`total_hits=0`：这些对象的直接指针字段里没有 vtable 0x220DE98 的
PlayerControlBehavior。B5/B8 的共享输入还会造成切武器只在前两个、锁定抽搐，说明两份
Pl0000 都在争用同一玩家输入/状态。

B9 把范围扩大到**生成前后的全进程私有可读内存**：在调用 builder 前做一次快照扫描，
生成+Transform 后再扫一次，对比哪些 `qword == g_module_base + 0x220DE98` 是新增的。

## B9 做什么

- 回到 B5：关卡内一次性生成、current Transform 复制、可见同步，其余不冻结/不清空；
- `b9.before`：builder 前扫描全部 **MEM_PRIVATE + PAGE_READWRITE/WRITECOPY** 的可读页
  （VirtualQuery 遍历，ReadProcessMemory 64KB 分块），找 qword == imagebase+0x220DE98；
  记录命中地址（最多256），不修改内存；
- 调用 builder + 正常 B5 流程；
- `b9.after`：再扫一次；对比 before 列表：
  - `b9.before_hit addr=...`：已有实例地址；
  - `b9.new_hit idx=... addr=0x... w0..w4=...`：after 新出现的位置，w0 预期=0x220DE98；
  - `b9.done ... before_hits=... after_hits=... new_hits=...`。
- 扫描最多 2GB、时长 `elapsed_ms`；若超限 `truncated=1`；若命中>256 `overflow=1`。
- 从扫描范围排除包含局部 target 变量的线程栈（防把自己的临时变量误当对象）。
- 无新 Hook，`hook.ready count=4 ... spawn_b9_enabled=1`。

## 制品

- `dist/Ng4SpawnB9-0.9.0.zip`：339,344 字节
  - SHA-256 `28C2C73C20F6922B7B7161345B787548F89E620E7F8C930FC6F30D2B6FB51299`
- `build/spawn-b9/WINMM.dll`：911,360 字节
  - SHA-256 `AB4A67F2AB548E270B6B33666EED157C7EDA06D4439BCECD6D0B793192EF3B38`
- 清单 id `ng4-spawn-b9`，version 0.9.0。
- 新日志：`<游戏目录>\Ng4Coop\ng4-spawn-b9.log`

## 操作（一次）

1. 关闭游戏；仍建议用备份/可丢弃存档（B9 仍会创建 clone，会复制 Transform）。
2. 管理器关闭 B8，启用 **“NG4 阶段B · 全内存定位 B9（生成前后扫 PlayerControlBehavior）”**，应用。
3. 正常启动、读普通存档，进入**可操作关卡**后站住。
4. 等自动触发（若没自动，在关卡内按 F8 一次）。
5. 第二个八云应如 B5 一样出现并同步。等扫描日志出现 `b9.done` 后（前后两次扫描，
   按钮可能会短暂卡一下属正常），发回 `Ng4Coop\ng4-spawn-b9.log`。

无需再测试切武器/锁定；B9 只是定位扫描。

## 判读

```text
b9.before call=... hits=<N> scanned_bytes=... elapsed_ms=...
b9.before_hit idx=... addr=...
...
b9.after call=... hits=<M> before_hits=<N> ...
b9.new_hit idx=... addr=0x... w0=0x... w1=... w2=... w3=... w4=...
b9.done ... after_hits=... before_hits=... new_hits=...
```

- `new_hits>0`：找到生成新出现的 PlayerControlBehavior 实例，`new_hit addr` 即实例地址；
  下一步对该实例做最小禁用或读取其字段，不再动整个 update。
- `new_hits=0` 但 before/after 有命中：PlayerControlBehavior 是既有共享对象，不是每角色
  新建；输入可能来自共享控制器。
- `before/after hits=0`：当前进程可见私有内存里没有这个 vtable 指针；可能是类型没被使用、
  对象不在可读私有区，或该类型不是当前控制路径，需继续换线索。
- `truncated=1` 或 `overflow=1`：扫描范围/条目上限不足，看 scanned_bytes 和计数再扩展。

构建：`RESULT PASS main=14 aux=3`、5 条 spawn AOB 唯一、`-Wall -Wextra` 无告警、LoadProbe exit0。
尚未实机。
