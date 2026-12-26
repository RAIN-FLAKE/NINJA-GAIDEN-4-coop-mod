# 阶段C · P2 Probe X9（0.20.0）— X8 + analog floats（移动通道）

## 改了什么（只加在 X8 上）
- X8: hook 0x6AFD70 后清 P2 action flags（已验证断开 攻击/跳/武器，武器切换正常）
- X9 新增:
  - x9.snap 的 p1/p2 字段加 6 个 float: an= (table+0x78,7c,80,84,88,8c) 的 [x,y,...] analog 向量
  - 0x6AFD70 detour 里（override 开启后）在清 flags 之后，将这 6 个 float 全清零
    （每次调用都清；来自 0x613950→0x6AFCE0 的 normalize会重算，但源已0）
  - x9.override log 加 avok / an= (清零前的6值)

## 请测（本次）
1. 只启用 X9 0.20.0；进关卡等 clone 出现
2. clone 出现后先原地不动 2~3 秒（等 x9.override.enabled）
3. 之后:
   - 移动 2 秒（看：P2 是否**终于也停住/不跟**）
   - 攻击一次
   - 按 1/2/3/4 各一下
   - 结束，发回 ng4-p2-probe-x9.log
4. 告诉我：移动是否还同步？其他动作是否仍断开（应同X8）？有没有崩？

## 预期
- 若移动是 analog floats 通道 → 移动停（X9 成功 = 独立输入全部达成）
- 若移动仍同步 → 还有第三条路径；看 x9.snap 的 an= 值：是不是被清零后（0）却仍移动 / 或没被清零
- 日志 x9.override 的 avok=1 an= 可显示原来（清零前）值是多少
- 其他 action 行为应与 X8 相同（攻击/跳/武器仍断）

## 制品
- dist/Ng4P2ProbeX9-0.20.0.zip  ZIP SHA256 1A73974245139A83ECB56954EA7076F761E861D9235902C057AE856A3B8C80FC
- build DLL SHA256 C78CAC623019E2B4336801E430FC513C0D664A623ED7498B666A49D76827C636 (936,448 B)
- LoadProbe exit0
