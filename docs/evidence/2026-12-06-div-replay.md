# 2026-12-06 · Sub-GHz 捕获/回放加固与“回放闭环”尝试

版本 **0.8.0-div.6** · code commit `99b49c7` · `hello.build=99b49c7` · DIV `/dev/ttyUSB0`,
C3 原厂 RF-Lab `/dev/ttyACM0`(未改固件,只走串口 `SEND`/`MODE`)。

背景:MVP-1 已知“空口回放闭环未完成”。本轮先修捕获质量与 replay 任务本身,再重测闭环。
**闭环仍未通过**,但把问题从“服务卡死/回放噪声”收敛到“DIV→C3 空口链路或 C3 解码期望”。

## 1. 修复(均已上机)

| 问题 | 证据 | 修复 |
|---|---|---|
| 捕获被噪声淹没 | 无信号/短促信号时 `pulses=4096 frames=27`,缓冲 7.4 s 就满,replay 只是发噪声 | ① <70 µs 毛刺成对合并;② 连续 60 ms 静默即结束捕获;③ 只保留最长且 ≥10 边的一帧 |
| RAM replay 永远不结束 | `state=running owner=subghz.replay` 持续 37 s,只能 STOP | `Job::Replay` 在电台就绪后把 `s_stage` 0→10(之前永远停在 0) |
| 一帧被拆到多个 tick | `chunked:1`,帧内出现毫秒级空洞 | `kReplayChunkUs` 90 ms → **400 ms**,一帧一次发完(“chunked:0”) |
| replay 的 PA 表被误改 | FREND0=0x11 选的是 **PATABLE[1]**,不是 [0] | 恢复 R1 的 `{0x00,0xC0,…}`(index1=0xC0) |

新增串口诊断:`SUBGHZ EDGES`(打印捕获边沿/电平)、`SUBGHZ TXTEST`(TX 配置 + MARCSTATE)。

**干净捕获实测**:C3 `SEND 2`(433M `1555304B`)→ DIV `capture` 得到 **51 边/1 帧**,
边沿序列 `L1934 H388 L1011 H386 … L9845`,即一个 EV1527 帧(24 bit + 帧间隙)。
`SUBGHZ TXTEST` 返回 `marcstate=0x13`(TX),电台确实进入了发射态。

## 2. 闭环仍未通过

| 步骤 | 结果 |
|---|---|
| C3 `SEND 2` → DIV capture | ✅ `OK capture pulses=51 frames=1 saved=cap_…bin`(干净时) |
| DIV replay(arm+confirm,x3–x8) | ✅ 任务完成 `OK replay pulses=51 … x3`,不再卡死 |
| C3 接收 | ❌ 未打印 `RX`/`LEARN`;`MON ON` 也看不到任何模块字节;C3 复位后 `MODE continuous` 返回 `ACK 0xF3` 仍无解码 |

排除项:C3 自身 `SEND` 正常(`ACK 0xF0`),DIV `MARCSTATE=0x13`,捕获波形能被 `SUBGHZ EDGES`
逐边核对。**剩余怀疑**:DIV 的 OOK 发射射频通路/天线切换、或 C3 模块对帧起始/重复方式的期望
(当前波形以帧间隙开头,理论上重复后应形成“长低+短高”的同步)。需要示波器/频谱仪或第二个
CC1101 接收端才能继续定位。

原始日志:[`2026-12-06-div-replay/replay-attempt.log`](2026-12-06-div-replay/replay-attempt.log)
(该次捕获只抓到噪声:75–237 边/12–32 帧,也说明捕获质量仍依赖信号强度——无信号时不会报错,
会拿噪声当“帧”;下一轮应加“无合法帧则 capture ok=0”)。

## 3. Build / Device

| 项 | 值 |
|---|---|
| RAM | 187,568 / 327,680 = **57.2%** |
| Flash / bin | 1,958,773 / 3,342,336 = **58.6%**;bin 1,959,136 B,sha256 `bece73b37bcf8c6b67fc1e6305e0eafd985719635e6a515696f1948be4e344cd` |
| HTTP 回归 | `div_device_check --out …/2026-12-06-div-mvp1-d`:**0 failures,13 快照**,heap 31,584 |
| 设备状态 | DIV 运行 0.8.0-div.6;C3 原厂固件未动 |

## 4. 未验证 / 下一步

- 回放闭环(核心):未通过;需要外部接收端确认 DIV 是否真在 433.92 发射。
- 捕获无信号时应报错而不是回放噪声(已记录,未实现)。
- 315 MHz / 其他码型未测;RSSI 门限/自动增益未接。
