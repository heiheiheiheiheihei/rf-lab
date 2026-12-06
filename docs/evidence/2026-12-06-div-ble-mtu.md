# 2026-12-06 · BLE 低 MTU 分片加固(0.8.0-div.7)

版本 **0.8.0-div.7** · code commit `589b819` · `hello.build=589b819`(设备实测)·
DIV `/dev/ttyUSB0`,C3 原厂 RF-Lab 固件(探针临时烧写后整片恢复)。

## 1. 问题

R6 的 BLE 通道只在 **MTU 247** 下验过。用 C3 `c3ble23`(强制 `setMTU(23)`)重测时:
一条 `state` ≈33 个通知、一个工具描述符 ≈50 个;NimBLE-Arduino 1.4.2 的 `notify()` 无返回值,
连续发送会丢 mbuf,实测表现为**第一条描述符被截断、第二条直接拼在同一行**:

```
RX {"t":"tool",...,"stream":{"":{"id":"wifi.beacon_spam",...
```

并且第 2 条工具与 `ack/event` 收不到。

## 2. 修复

`div_ble.cpp` 的 `sendLine()` 按 MTU 分片后**限速**:`chunk < 64` 时每片等待 25 ms
(约一个连接间隔),`MTU 247` 保持 2 ms 快路径。这是速率控制,不是流控
(NimBLE-Arduino 不暴露 `ble_gatts_notify_custom` 的返回码)。

## 3. 上机结果

| 场景 | 结果 |
|---|---|
| MTU 23(修复前) | 工具第 1 条截断 + 第 2 条拼接;ack/event 丢失 |
| MTU 23(修复后) | hello ×2(重连)、`tools` 元数据、**2 条完整 `tool` 行**、`ack accepted=1`、`event done "OK scan aps=17 ch=1"`、5 次错 PIN 断开 |
| MTU 247(div.7 回归) | hello、2 条完整描述符、ack、`event done "OK scan aps=15 ch=1"`、5 次错 PIN 断开 |

原始日志:[`2026-12-06-div-ble-mtu/c3-mtu23-before-pacing.log`](2026-12-06-div-ble-mtu/c3-mtu23-before-pacing.log)、
[`c3-mtu23.log`](2026-12-06-div-ble-mtu/c3-mtu23.log)、
[`c3-mtu247.log`](2026-12-06-div-ble-mtu/c3-mtu247.log)。

## 4. Build / Device

| 项 | 值 |
|---|---|
| RAM | 187,568 / 327,680 = **57.2%** |
| Flash / bin | 1,958,789 / 3,342,336 = **58.6%**;bin 1,959,152 B,sha256 `957d03606ed6e112e4814d75007fb08b886aefa80a8d77096267054439c91300` |
| HTTP 回归 | `div_device_check --out …/2026-12-06-div-mvp1-e`:**0 failures,13 快照**,`wifi.scan aps=18`、`capture saved=cap_252808.bin` |
| C3 | 测后已回写原厂 4 MB 镜像,`# net LAN OK 192.168.5.143` |

## 5. 未验证

- 中间 MTU(如 64/128/185)未逐一测;手机协议栈(Android/iOS)未测;
- BLE 低 MTU 下持续高频事件(如 BLE sniffer)时延未测;
- 广播暂停与 legacy BLE spam 同时运行仍未验。
