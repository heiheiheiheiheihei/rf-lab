# 2026-12-06 · C3 → DIV 解码储存 → DIV 回放 → C3 接收

版本 **0.8.0-div.8** · code commit `e3bf30b` · `hello.build=e3bf30b`(设备实测)·
DIV `/dev/ttyUSB0`,C3 原厂 RF-Lab(YS-RF34DL) `/dev/ttyACM0`。

## 1. 结论

**闭环成立(24 bit 载荷)**:C3 `SEND 1`(433M `5555034B`)→ DIV 捕获并解码为
`code=555503` → 回放 → C3 打印 `RX id=1 band=433M code=5555034C`。
第 4 字节 `4C` 与 C3 记录的 `4B` 不同,是 C3 模块**自己补的元数据/振荡器字节**;
空口帧只传 24 bit 载荷(两次独立实验都只差这一字节)。

为排除“C3 先发射把自身模块弄挂”的影响,又做了不依赖 C3 发射的验证:
`SUBGHZ CODE 555503` 注入 → DIV 回放 → C3 同样打印 `RX id=1 code=5555034C`。
说明 **DIV 的解码、再生波形、OOK 发射链路都工作**。

## 2. 实现(0.8.0-div.8)

| 能力 | 说明 |
|---|---|
| 解码 | 捕获后按 EV1527 解 24 bit:同步可出现在帧首或帧尾(捕获从帧中间开始时),两种方向都试;`code/bits/decoded` 进 `done` 事件 |
| 储存 | 解码成功时在 `.bin` 旁写同名 `.txt`(如 `cap_7105.txt`),内容 `code=… bits=24 freq=433.920MHz pulses=… rssi=…`;另可在内存中保留供回放 |
| 回放 | 有解码码时按标准 EV1527 时序**重新生成**波形(380/9800 同步,380/1140 位),不再回放原始边沿;无解码码时退回原始边沿 |
| 捕获窗口 | 至少 2.5 s 且检测到 ≥40 边后才允许“静默结束”——之前环境噪声会让捕获在遥控帧到达前就结束 |

调试命令:`SUBGHZ CODE <hex>`(注入码)、`SUBGHZ SAVE/READ <name>`(sidecar 读写)、
`SUBGHZ EDGES`(边沿)、`SUBGHZ TXTEST`(TX 状态)。

## 3. 上机记录

完整循环日志:[`2026-12-06-div-decode-replay/full-loop-id1.log`](2026-12-06-div-decode-replay/full-loop-id1.log)

```
CAP OK capture pulses=51 frames=1 code=555503 saved=cap_7105.bin
    {'code':'555503','bits':24,'decoded':1,...}
C3_RX 'RX id=1 band=433M code=5555034C'
```

Sidecar 读写:[`2026-12-06-div-decode-replay/sidecar.log`](2026-12-06-div-decode-replay/sidecar.log)

```
> SUBGHZ CODE 555503      -> [sg] code=555503 edges=50
> SUBGHZ SAVE verify.txt  -> [sg] save /subghz/verify.txt: ok
> SUBGHZ READ verify.txt  -> [sg] code=555503 bits=24
```

## 4. C3 侧硬件限制(重要)

YS-RF34DL 模块**完成一次空口解码后就不再应答**:`SEND` 等不到 `0xF0`,`RECOVER`
三个波特率全失败,`MODE` 也无 `0xF2/F3`;只有把 C3 USB 拔插(彻底断电)才恢复。
本轮出现 3 次,均以拔插恢复。因此:

- 每次“抓码→回放→接收”实验前需要给 C3 断电一次;
- 多码连续测试无法在一轮上电内完成(id2/id5 在模块已失聪后自然收不到);
- 这不是 DIV 侧问题:同一 DIV 固件、同一波形,在模块刚上电时能收到。

## 5. Build / Device

| 项 | 值 |
|---|---|
| RAM | 187,576 / 327,680 = **57.2%** |
| Flash / bin | 1,960,729 / 3,342,336 = **58.7%**;bin 1,961,088 B,sha256 `e5f38735f4ddc9f80c5841c8035b60fd64acb1b1473bd3681db82a897e1f2da9` |
| HTTP 回归 | `div_device_check --out …/2026-12-06-div-mvp1-f`:**0 failures,13 快照**,heap 31,832 |
| 设备 | DIV 运行 0.8.0-div.8;C3 原厂固件未改 |

## 6. 未验证 / 下一步

- 第 4 字节语义(按钮/振荡器)未完全确认,只需 24 bit 载荷即可复现;
- 多码连续回放受 C3 模块“一次解码后失聪”限制,未做批量统计;
- 315 MHz、不同协议(非 EV1527)未测;
- 无信号时捕获仍可能把噪声当帧(decoded=0 可区分),下一轮可让 capture 直接报错。
