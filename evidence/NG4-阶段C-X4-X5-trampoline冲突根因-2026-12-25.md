# NG4 · 阶段C · X4/X5 trampoline 崩溃根因：DINPUT 已 hook 0x608730

## 一句话

`0x608730` 早已被 **Playable Ayane DINPUT8** 的 `weapon_input_update` hook 占用（e9 rel32）；
我们 X4/X5 晚装时把它的 e9 当成“原始字节”抄进 trampoline，e9 是位置相关跳转，搬走后位移失效，崩溃地址就是它被算出来的假目标。

## 证据链

1. DINPUT8.dll 的 Steam 版 name→RVA 表（两处相同表）：
   - `weapon_input_update` → **0x608730**（name ptr 表项 0x374760→0x374768 value; 0x375410→0x375418; 0x375b60→0x375b68)
   - 同表: weapon_button_query 0x612cb0, weapon_direction_select 0xcbf680,
     weapon_component_lookup 0x12739d0, weapon_model_apply 0x627f80,
     weapon_model_assign 0x569440, weapon_model_component 0x84bb0, weapon_model_resolve 0xf16ff0...
   （另一套表里 weapon_input_update=0x608220，应是别的版本；Steam此表是0x608730）
   ⇒ X2/X3/X4/X5 我们要挂的 0x608730 就是 DINPUT 的 weapon_input_update 目标。

2. X4 结果： late install 后 `trampoline_bytes=e9 1f 81 9e ff 56 48 8b ec 48 83 ec 78 48 8b f9`
   前5字节是 e9 rel32；原始代码应是 40 55 53 57 41 56 ... 。
   X5 的 `x1.wp.tramp.repair after_install` 没有打（因为 memcmp 相同 → memcmp==0 → 返回 true），
   ⇒ `g_weapon_hook.original` 就是这个 e9 串 → 读到的“原始字节”本来就是 DINPUT 的跳转。
3. 算术验证：我们把 e9+disp 原样复制到 trampoline，执行时：
   X5: 0x1aaa3b80000 + 5 + (−0x617ee1) = **0x1aaa3568124** = exception RIP/address
   X4: 0x2a4ffe20000 + 5 + (−0x617ee1) = **0x2a4ff808124** = exception RIP/address
   两次完全一致。
4. X1（没有挂 0x608730）一直稳定，还能跑探针/克隆/N1d → 完全符合“DINPUT hook 正常、我们别碰即可”。
   X2/X3 黑屏/0x60873a 很可能也是同一冲突的另一面（我们早装 FF25 / DINPUT 之后又处理它），暂未逐字节证明。

## 结论 / 教训

- **不可再 hook 0x608730**（DINPUT 的 weapon_input_update 已占）。
- 不可把别人 hook 留下的 `e9 rel32` 当 original_bytes 再 copy 到别处。
- X2/X3/X4 的“0xA15A0 问题/启动时机问题”判断都是表象；真正原因是**与 DINPUT hook 冲突**。
- 下一步若还要 trace 武器切换：应选 DINPUT 没占的入口（如 0x571EB3 调用点的某一可安全点，或 DINPUT 表未列出的子函数），
  但需重新静态评估它的 hook 安全性、steal、AOB、相对跳转；在完全确认前**不再发测试包**。


## 追加（继续静态）

- 抽取 DINPUT Steam 版 hook 目标全表 → `dinput-steam-hook-targets.json`（125条）。
  已占用（DINPUT hooked）的含 0x608730,0x612cb0,0xcbf680,0xcbfa80,0xcb2b30,0x12739d0...
  未占用（FREE）的：0x571E50(Pl0000Impl::update),0x571EB3(call site),0x60B6C0,
  0x12739F0,0x50AC30,0x1288A30,0x9A960,0xA1580,0xCBF0A0,0xCBBC0...
- 0x608730 的直接 callee 中 8x wep_query,4x direction_select,4x loadout_get,6x lookup 都被 DINPUT 占；
  其余 (0x1288a00,0x9a960,0xa1580,0xa15a0,0xcbf0a0,...) FREE。
- DINPUT 的 weapon_input_update 回调 = 0x16BF60 (之前30 hook表)，不是转发trampoline的thunk:巨大(栈0x680)，
  大量调用 → 它可能**替换**了原 0x608730 的行为（是否调原函数待证）。
  ⇒ X1 阶段“武器切换异常”可能本来就是 DINPUT hook 的副作用，不等于我们的P2克隆问题。
- 下一步纯静态：判断 DINPUT callback 是否调用原函数（找其 trampoline/原地址引用）；
  以及选择 DINPUT 未占的安全入口（0x571E50/0x571EB3/0x60B6C0等）的可行性。
