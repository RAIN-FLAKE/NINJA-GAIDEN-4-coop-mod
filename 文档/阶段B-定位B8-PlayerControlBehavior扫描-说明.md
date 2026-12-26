# NG4 阶段 B · B8：只读扫描真正的 PlayerControlBehavior

版本 0.8.0（2026-12-25）。

## 为什么有 B8

B7 试的 `BehaviorComponent+0x1c8` 实际是 Pl0000 wrapper 指针（vtable 0x216e688），
不是 `PlayerControlBehavior`；清空它导致 clone 消失（B7 已废弃）。

现在已确认 `app::PlayerControlBehavior` 的 type getter 0xCEB2D0 在
**vtable 0x220DE98 的 slot0**。B8 回到 B5 行为（生成 + Transform，clone 可见并同步），
然后**只读扫描**以下对象的指针字段，找第一 qword == `g_module_base + 0x220DE98` 的对象：

- new/current 的 Entity (0x870)
- Pl0000 wrapper (0x760)
- Pl0000Impl (`[wrapper+0x28]`, 0xC000)
- BehaviorComponent (`0x84840`, 0x400)
- aux (`[entity+0x750]`, 0x1000)

没有新的清空/冻结动作、没有新增 Hook。生成与可见性全部同 B5。

## 制品

- `dist/Ng4SpawnB8-0.8.0.zip`：339,407 字节
  - SHA-256 `B303C3BA4DC7F39D1FF2293F9B54CED44E6E286C82C9241B6A46A9595393BE1C`
- `build/spawn-b8/WINMM.dll`：912,896 字节
  - SHA-256 `13BDAD3C2F01B4332C0FC70AEFCC2CE459064AB0D65C53291F8BC68A26A2605D`
- 清单 id `ng4-spawn-b8`，version 0.8.0。
- 新日志：`<游戏目录>\Ng4Coop\ng4-spawn-b8.log`

## 操作

1. 关闭游戏；建议仍用备份/可丢弃存档（B8 仍会创建 clone 和复制 Transform）。
2. 管理器关闭 B7，启用 **“NG4 阶段B · 定位 B8（扫描真正的 PlayerControlBehavior）”**，应用。
3. 正常启动、读普通存档，进入**可操作关卡**后站住。
4. 等自动触发；没自动就在关卡里按 **F8 一次**。
5. 这次应和 B5 一样出现第二个八云并跟主角同步；请确认它出现后发日志即可。
6. 发回 `Ng4Coop\ng4-spawn-b8.log`。

## 日志要点

```text
spawn.* 同 B5：spawn.return new_entity=... → spawn.pl0000 ... vtable_ok=1
spawn.transform.done copied_position=1 copied_rotation=1
b8.config call=... target_vtable_rva=0x220de98 new_entity=... new_pl0000=...
          new_impl=... new_behavior=... new_aux=...
          new_behavior_vtable_rva=0x2322da8 current_entity=... current_impl=...
b8.root.behavior_component ... new_rva=0x2322da8 current_rva=0x2322da8
b8.scan root=new_impl base=0x... want=0xc000 checked=... hits=...
b8.hit root=new_impl off=0x... ptr=0x... vtable_rva=0x220de98
...
b8.done total_hits=...
```

### 判读

- `b8.hit root=new_*`：找到新 clone 的 PlayerControlBehavior 实例及其字段偏移。
  下一步对它单独禁能，而不再冻结整个 update。
- 只有 `root=current_*` 命中：clone 没有独立实例（可能共享原主角的/输入来自别处）。
- `total_hits=0`：这 10 个对象根的直接指针字段没有该 vtable，下一轮扩大范围或换路径。
- `b8.scan checked` 小于 `want` 表示到未可读页提前停，正常；`checked` 是实际读到的字节。

构建：`RESULT PASS main=14 aux=3`、5条 spawn AOB 唯一、`-Wall -Wextra` 无告警、
LoadProbe exit0。尚未实机。
