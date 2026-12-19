# 2026-12-19 · Flipper 移植:与 C3 互测 Sub-GHz 射频(315 / 433.92 MHz)

关联:[`../09-ref-flipper-port.md`](../09-ref-flipper-port.md) ·
[`../../firmware-flipper/README.md`](../../firmware-flipper/README.md)
(旧 DIV 固件的 C3/DIV 互测记录见主仓库 `master` 的 `2026-12-13-three-device-matrix.md`)

状态:**Device PASS**(Sub-GHz Read 接收 + Sub-GHz 发射双向、315/433.92 双频段、两组码均通);
Frequency Analyzer / RF Spectrum / Read RAW / GUI Saved 回放 / 距离与 30 min soak 未测。

## 环境

| 设备 | 接口 | 固件 / 配置 |
|---|---|---|
| ESP32-DIV V2(DUT) | 控制台 `/dev/ttyUSB0`(CP2102);RPC 原生 USB(`80:45:6B:43:C1:E4`) | Flipper32 移植版,含本次 RMT TX 修正;`furi_esp32.bin` **2,611,904 B(0x27DAC0,41.95%)**,sha256 `0ba446d6faf711d3ce31b82496903bdfbe4cefbdb6c02371598ea2b9e5c1d673` |
| ESP32-C3(RF-Lab 对端) | `/dev/ttyACM1`(USJ `50:78:7D:62:1B:58`,115200 CDC) | `0.7.2` build `68b2bf5` + YS-RF34DL 固定码模块;`SEND` 回 `ACK 0xF0` 约 810 ms;码库 29 条 |

DIV 端 CC1101:SPI3(SCK12/MISO13/MOSI11/CS5),GDO0=6,GDO2=3,无频段切换脚;
Flipper Sub-GHz 运行在 `Ext` 设备槽(该端口 `cc1101_ext` 与 `cc1101_int` 都落到
`furi_hal_subghz`,实际使用板载 CC1101)。C3 侧 YS-RF34DL 发 EV1527/PT2262 族 24-bit
固定码,Flipper 用 `Princeton` 协议解码/编码。

## 结果矩阵

### C3 发 → DIV Flipper 收(Sub-GHz → Read)

| 频段 | C3 命令/原始码 | C3 应答 | DIV 接收结果(Receiver Info) | 判定 |
|---|---|---|---|---|
| 433.92 MHz | `SEND 1` / `5555034B` | `ACK 0xF0` 814 ms | **Princeton 24bit**;`Key:0x00555503`;`Sn:0x05555 Btn:03 (8b)`;`Te:348us GT:Te*28` | ✅ |
| 315.00 MHz | `SEND 21` / `5555034B` | `ACK 0xF0` 811 ms | **Princeton 24bit**;`Key:0x00555503`;`Sn:0x05555 Btn:03 (8b)`;`Te:348us GT:Te*28` | ✅ |
| 433.92 MHz | `SEND 2` / `1555304B` | `ACK 0xF0` 811 ms | **Princeton 24bit**;`Key:0x00155530`;`Sn:0x01555 Btn:30 (8b)` | ✅ |
| 315.00 MHz | `SEND 22` / `0F0F0F4B` | `ACK 0xF0` 810 ms | **Princeton 24bit**;`Key:0x000F0F0F`;`Sn:0x0F0F0 Btn:F (4b)` | ✅ |

- DIV 控制台 `SubGhzReceiver: DECODE SUCCESS: protocol='Princeton' type=1`:
  433.92 一次发送解出 **6** 帧、315 一次发送解出 **7** 帧;
  `SubGhzHistory: serialize: status=0 preset='AM650' freq=433920000/315000000`。
- 接收列表截图分别显示 `Princeton 555503`、`Princeton 155530`、`Princeton 0F0F0F`。
- 说明:调频在 Receiver `Config → Frequency` 中选 `433.92` / `315.00`(驱动显示 `Ext`、
  `AM650`、`Fixed scan...`);`Config` 退出后历史列表不清空(跨频段保留同一会话条目),
  不影响解码/信息页。

### DIV Flipper 发 → C3 收

DIV 端写入 `.sub`(RPC storage):

```text
Filetype: Flipper SubGhz Key File
Version: 1
Frequency: 433920000            # 或 315000000
Preset: FuriHalSubGhzPresetOok650Async
Protocol: Princeton
Bit: 24
Key: 00 00 00 00 00 55 55 03    # 其余用例跑 00 00 00 00 00 15 55 30 / 00 00 00 00 00 0F 0F 0F
TE: 348
Guard_time: 28
Repeat: 4
```

通过 RPC `AppStart("Sub-GHz","RPC")` → `AppLoadFile` → `AppButtonPress`(持续 2.5 s) →
`AppButtonRelease` → `AppExit` 发射;C3 串口实时监听:

| 频段 | DIV Princeton Key | C3 接收串口输出 | 判定 |
|---|---|---|---|
| 433.92 MHz | `0x555503` | `RX id=1 band=433M code=5555034A` | ✅ |
| 315.00 MHz | `0x555503` | `RX id=21 band=315M code=5555034A` | ✅ |
| 433.92 MHz | `0x155530` | `RX id=2 band=433M code=1555304A` | ✅ |
| 315.00 MHz | `0x0F0F0F` | `RX id=22 band=315M code=0F0F0F4B` | ✅ |

- C3 身份按 `band + 前 3 字节 code` 匹配,末字节 `4A/4B` 是 YS 模块按捕获时序重算的
  osc 参数(与此前主仓库 master `2026-12-13-three-device-matrix.md` 315 闭环的 `4C/4B` 现象一致)。
- 四个用例 RPC 均返回 `status=0`(load/press/release/exit);DIV 控制台无 RMT/GFX/panic 错误。
- 与旧 DIV Arduino 固件不同(旧固件 433.92 收发都不通),Flipper 移植版
  **433.92 与 315 均双向通过**。

## 发现并修复:DIV 发射首次失败(RMT payload 不在内部 RAM)

首次 DIV→C3 发射时,RPC 全部返回 `status=0`,但 C3 收不到,同时 DIV 控制台报:

```text
E (9488) rmt: rmt_transmit(554): payload not in internal RAM
E (9488) FuriHalSubGhz: Failed to start RMT transmission: ESP_ERR_INVALID_ARG
```

根因:`components/furi_hal/furi_hal_subghz.c` 的
`furi_hal_subghz_start_async_tx()` 使用 `static const uint8_t tx_marker = 0xA5;`
作为 `rmt_transmit()` 的 payload;该板 `sdkconfig` 打开
`CONFIG_RMT_ISR_IRAM_SAFE=y`,IDF 要求 payload 指针位于内部 RAM,而 `const` 静态量在
flash,于是直接返回 `ESP_ERR_INVALID_ARG`(ASYNC TX 从未启动)。

修复(patch 内):改为 `static uint8_t tx_marker = 0xA5;`(放 DRAM,生命周期覆盖异步事务)。
重新构建烧录后,上述 4 个发射用例全部通过,无 RMT 错误。该 bug 对所有开启
`CONFIG_RMT_ISR_IRAM_SAFE` 的板子都成立,已写入 `0001-esp32div-board.patch`。

## 证据文件

- [`2026-12-19-flipper-rf-c3.log`](2026-12-19-flipper-rf-c3.log):DIV 解码日志 + C3 RX 原始行。
- [`2026-12-19-flipper-rf-rx-433-list.png`](2026-12-19-flipper-rf-rx-433-list.png) /
  [`…rx-433-info.png`](2026-12-19-flipper-rf-rx-433-info.png):433.92 收 `555503` 列表与信息页。
- [`2026-12-19-flipper-rf-rx-315-list.png`](2026-12-19-flipper-rf-rx-315-list.png) /
  [`…rx-315-info.png`](2026-12-19-flipper-rf-rx-315-info.png):315 收 `555503` 列表与信息页。
- [`2026-12-19-flipper-rf-rx-433-id2-info.png`](2026-12-19-flipper-rf-rx-433-id2-info.png):
  433.92 收第二码 `155530`。
- [`2026-12-19-flipper-rf-rx-315-id22-info.png`](2026-12-19-flipper-rf-rx-315-id22-info.png):
  315 收第二码 `0F0F0F`。
- 主机端测试:`firmware-flipper/tests` 16 tests OK;`0001-esp32div-board.patch` 在 pin
  checkout 上 `apply.sh` 重新应用校验通过。

## 未覆盖

- Frequency Analyzer / RF Spectrum / Read RAW 抓取 / 在 GUI 里保存 `.sub` / GUI
  Saved 菜单回放(本次发射走 RPC Sub-GHz TX 场景,协议栈与硬件路径相同);
- 距离/衰减、长时间重复发射与 30 min soak、Sub-GHz 其它协议族(仅测 Princeton/固定码);
- NRF24 #1 与 IR 空口(本次仅 CC1101 ∪ YS-RF34DL)。
