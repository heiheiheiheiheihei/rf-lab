# 2026-12-20 · Flipper 移植:板载 NRF24 #3 ↔ #2 空口收发闭环

关联:[`../09-ref-flipper-port.md`](../09-ref-flipper-port.md) ·
[`2026-12-20-flipper-capability-matrix-r2.md`](2026-12-20-flipper-capability-matrix-r2.md) ·
[`2026-12-20-flipper-p0-scope-memory.md`](2026-12-20-flipper-p0-scope-memory.md) ·
旧硬件 bring-up [`2026-12-05-div-v2-bringup.md`](2026-12-05-div-v2-bringup.md) §3.1.12

状态:**Device PASS(空口闭环)**。终版固件 `9296fd23…21eb` 上,通过 RPC
`app_start("nrf24","selftest")` 运行 NRF24 自检:三颗模块 SPI probe 全部通过;
**#3 → #2 与 #2 → #3 双向各 20/20 包 TX_DS、20/20 RX、20/20 32 字节 payload 完全一致**
(channel 76,1 Mbps,PA_MIN,`RF_SETUP=0x00`),自动 ACK/CRC 与无 ACK/无 CRC 两种模式均为
20/20;日志 `result PASS`,退出 `App returned: 0`,free heap 恢复 83,236 B。

## 测试配置与实现

- 自检入口:`applications/main/nrf24/nrf24_selftest.c`(`BOARD_NRF24_EXTRA_DESELECT` 下),
  由 `nrf24_app.c` 的 `args == "selftest"` 触发;无 GUI,结果写 UART0 `[Nrf24ST]`。
- SPI 约束:ESP32-S3 SPI3 只有 3 个硬件 CS 槽(SD + NRF24 #1 + 第二颗);selftest 先
  probe #1(CE15/CSN4)与 #2(CE47/CSN48),随后释放 #1 的 SPI device 再初始化 #3
  (CE14/CSN21),从而可以在 #2 与 #3 之间双向收发。退出时 `nrf24_hw_deinit` 重新释放
  device 并把 14/21 引脚还给 IR。
- 选择 channel 76 / 1 Mbps / PA_MIN 的依据:旧 RF-Lab bring-up 实测 #3 TX/RX 正常、
  #2 RX 正常而 #2 TX 边缘,当时 #1 不可用;本轮先验证同配置下当前 Flipper 固件的
  GFSK 包收发链(地址 5 字节 `E7E7E7E7E7`,静态 32 字节 payload,每方向 20 个不同 payload)。

## 实测结果(终版固件)

完整日志:[`2026-12-20-flipper-nrf24-loop.log`](2026-12-20-flipper-nrf24-loop.log)。

```text
[Nrf24ST] begin (ch=76, 1Mbps, 32-byte payload, PA_MIN)
[Nrf24ST] probe #1: 0x55->0x55 0x2A->0x2A
[Nrf24ST] probe #2: 0x55->0x55 0x2A->0x2A
[Nrf24ST] probe #3: 0x55->0x55 0x2A->0x2A
[Nrf24ST] TX#3->RX#2 ch=76 1Mbps rf_setup=0x00 aa_crc=1: tx_ds=20/20 rx=20/20 match=20
[Nrf24ST] TX#2->RX#3 ch=76 1Mbps rf_setup=0x00 aa_crc=1: tx_ds=20/20 rx=20/20 match=20
[Nrf24ST] TX#3->RX#2(noAA) ch=76 1Mbps rf_setup=0x00 aa_crc=0: tx_ds=20/20 rx=20/20 match=20
[Nrf24ST] TX#2->RX#3(noAA) ch=76 1Mbps rf_setup=0x00 aa_crc=0: tx_ds=20/20 rx=20/20 match=20
[Nrf24ST] result PASS (probes=111 3->2=20/20 2->3=20/20)
```

- 三路 probe 均能写入并回读 `RF_CH` `0x55/0x2A`;
- 两个方向在自动 ACK/CRC 与关闭 ACK/CRC 下均 20/20,且读回 payload 逐字节匹配;
- 退出 `App returned: 0`,`Application stopped. Free heap: 83236, min=77520`,无错误。

## 与旧失败/旧证据的对照

- 本轮早期诊断曾用 #1 ↔ #2/#3 在 channel 40、2 Mbps、无 ACK/CRC 下测试,接收端 0 包、
  TX_DS=1;旧 bring-up 也记录 **#1 SPI 可读但 2.4G 链路不可用**(`2026-12-05` §3.1.5/§3.1.12)。
  因此空口闭环改用旧 bring-up 已确认健康的 **#2/#3** 对,并采用其 channel/速率/PA 配置。
- 旧 bring-up 的 `#2 TX 边缘`(33/100)在本轮 20 包样本中未复现;可能是因为本轮
  `RF_SETUP=0x00`(PA_MIN)且 #2/#3 距离/朝向与当时不同。这里只记录当前实测 20/20,
  不外推到距离/长期稳定性。
- Flipper 的 NRF24 GUI 应用(Spectrum/Jammer/MouseJacker 等)仍以 #1 为活动收发通道;
  本次新增的是可用于 bench 验证的 `nrf24` `selftest` 参数,没有改 GUI 功能的默认通道。

## 边界

- 仅验证机内 #3↔#2 短距离(同板)空口包收发;未测距离、遮挡、PA_MAX 饱和、其他速率/
  信道、连续压力/误包率。
- 未验证 MouseJacker/HID 攻击、Jammer 实际压制效果、或与外部 NRF24 设备的互操作。
- 自检通过 RPC `app_start` 运行,不是菜单功能;正常菜单启动仍为原有 NRF24 GUI。
