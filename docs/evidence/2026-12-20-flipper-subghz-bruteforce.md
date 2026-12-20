# 2026-12-20 · Flipper 移植:Sub-GHz BruteForce 4.0 实际发射(PT2262 433 MHz → 对端 C3 接收)

关联:[`../09-ref-flipper-port.md`](../09-ref-flipper-port.md) ·
[`2026-12-20-flipper-capability-matrix.md`](2026-12-20-flipper-capability-matrix.md) ·
[`2026-12-20-flipper-readraw-433.md`](2026-12-20-flipper-readraw-433.md)

状态:**Device PASS(部分)**:终版 P0 固件 `4fb52f2c…f458`(node `07e281d`)上,
Sub-GHz → BruteForce 4.0 选择 `PT2262 24bit 433MHz` 并启动攻击,UI 计数从
`0022/6561` 推进到 `0090/6561`;对端 C3(YiSheng YS-RF34DL,433M)串口先后收到
**8 帧**改变中的码字(`00000350` → `01000350`),证明 DIV 端实际在 433 MHz 空口发射且
攻击码字在步进。C3 把每帧标为 `bad frame`(PT2262 24-bit 帧与 YS 模块固定码帧格式
不匹配),因此本次只验证 **发射与码字变化**,不把它算作对端协议解码闭环。

## 步骤与原始结果

自动流程、C3 串口行与 UART 摘要:[`2026-12-20-flipper-subghz-bruteforce-c3.txt`](2026-12-20-flipper-subghz-bruteforce-c3.txt)。
UI 截图:[选择攻击](2026-12-20-flipper-subghz-bruteforce-list.png)、
[参数页](2026-12-20-flipper-subghz-bruteforce-setup.png)、
[运行 0022/6561](2026-12-20-flipper-subghz-bruteforce-run1.png)、
[运行 0090/6561](2026-12-20-flipper-subghz-bruteforce-run4.png)。

1. 通过 RPC 启动 `subghz` → 进入 BruteForce 4.0 列表,选中
   **`PT2262 24bit 433MHz`**(列表还含 `PT2262 24bit 430.5MHz` 与 `BF existing dump`)。
2. 参数页:`Save`、`Resend`、`0000/6561`、`PT2262 24bit 433MHz`、`-1` / `Start` / `+1`。
3. 按 OK 启动攻击:运行页显示 `0022/6561` → 截图时 `0090/6561`,`x4 repeats`,
   底部 `Stop`;屏幕右侧发射图标亮起。
4. 对端 C3(/dev/ttyACM1,115200)串口在约 2.3 s–17.5 s 收到(时间相对攻击开始):

   ```text
   2.31 RX band=433M code=00000350 (bad frame: addr/button 0 or osc outside 0x30..0xF0)
   5.82 RX band=433M code=00330350 (bad frame: ...)
   7.74 RX band=433M code=00430350 (bad frame: ...)
   9.45 RX band=433M code=00530350 (bad frame: ...)
   10.45 RX band=433M code=005D0350 (bad frame: ...)
   11.55 RX band=433M code=00750350 (bad frame: ...)
   15.67 RX band=433M code=00F00350 (bad frame: ...)
   17.45 RX band=433M code=01000350 (bad frame: ...)
   ```

5. 停止攻击并退出 Sub-GHz:`App returned: 0`,`Application stopped. Free heap:
   95,800, min=12,880`,RPC `ping` 正常,无 panic/OOM。

## 判定与边界

- **PASS(发射侧)**:UI 计数步进 + C3 在 433M 收到多个不同码字,证明 BruteForce
  实际驱动 CC1101 发射,而非只在界面计数;`x4 repeats` 与多次码字对应。
- **未闭环**:C3 的 YS-RF34DL 将其判为 `bad frame`(帧结构/振荡范围不符合固定码
  解码条件),因此没有“对端正确解码出某个可用遥控码”的结论;PT2262 24-bit 编码
  本身未在逻辑分析仪/CC1101 解码器上复核。
- 其它协议条目(`PT2262 24bit 430.5MHz`、`BF existing dump`)与其它频段未逐一测试;
  BruteForce 对真实门禁/遥控器的命中率不在本次验证范围。
