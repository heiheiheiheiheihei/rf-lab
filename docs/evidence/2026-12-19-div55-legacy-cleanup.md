# div.55 — B 组 LEGACY 画面验证与退出清理修复

日期: 2026-12-19
分支: `hw/esp32div`
固件: `0.8.0-div.55`
提交: `559bbb9`

## 结论

B 组把 LEGACY 大数组改为按需 heap 后，逐个用旧 TFT 菜单进入/退出验证时发现：
**旧菜单外层 SELECT 判断可能在功能自己的 teardown 之前跳出**，导致 WPS Scanner 等
缓冲区分配后未释放(实测 `[mem] wps alloc` 后无 free)。已补旧主循环空闲清理钩子并重新验证：
Hidden / WPS / ARP / Karma / Replay / PacketMonitor / BLE Sniffer **全部观察到了分配与释放**。

## Build

| 指标 | div.54 (`6976a88`) | div.55 (`559bbb9`) |
|---|---:|---:|
| 链接 RAM | 143,280 B / 327,680 = 43.7% | 143,280 B / 327,680 = **43.7%** |
| Flash (app 槽) | 2,029,413 B = 60.7% | 2,029,765 B = **60.7%** |
| `check_size.py` app | 2,029,776 B | 2,030,128 B |
| `firmware.bin` sha256 | — | `268d079c558bec9b46b4aaa39a9f73ecddff1ba4d1eb74f2e3ff3e68836b652f` |

设备 `hello`: `{"fw":"0.8.0-div.55","build":"559bbb9"}`。
BLE-only 启动 heap: **115,372 B**;Host tests **PASS**;contract **PASS**
(49 tools / legacy=14 / desc=23656 B)。

## 修复

- 在旧菜单主循环 `loop()` 中，`handleButtons()` 之后当 `!feature_active` 时调用:
  - `divLegacyWifiCleanup()`: Hidden / WPS / ARP / Karma / PacketMonitor
  - `divLegacySubghzCleanup()`: ReplayAttack
- 各 `cleanupIdle()` 只在对应延迟缓冲区仍存在时动作；正常退出已 teardown 时为空操作。
- Karma 空闲清理走静音路径：停 promiscuous/portal/AP 后在 `s_mux` 下置空 `s_list` 并释放，
  不重绘 Karma 页面，避免污染旧菜单。
- 不保留块级调试打印。

## Device 验证方法

旧菜单是 one-way handoff，功能在主循环内阻塞，串口无法直接驱动按钮。验证时临时加入:
- 串口 `UI BTN <pin> <delay> <hold>` 定时按钮注入
- 各 ensure/release 的 `[mem] ... alloc/free` 串口 trace

**这些临时改动已从最终 `559bbb9` 代码移除**；旧菜单原生的触摸/按键仍可用。

## LEGACY 逐项结果(临时 trace 证明分配/释放)

| 功能 | 串口观察 | 退出后 heap(参考) |
|---|---|---:|
| Hidden SSID Reveal | `[mem] hidden alloc` → `[mem] hidden free` | 98,900 |
| WPS Scanner | `[mem] wps alloc` → `[mem] wps free` | 98,716 |
| ARP Scanner | `[mem] arp alloc` → `[mem] arp free` | 98,716 |
| Karma Attack | `[mem] karma alloc` → `[mem] karma free` | 98,756 |
| SubGHz Replay Attack | `[mem] replay fft alloc` → `[mem] replay fft free` | 140,540 |
| PacketMonitor | `[mem] ptm fft alloc` → `[PCAP] ...` → `[mem] ptm fft free` | 32,932 |
| BLE Sniffer | `[mem] ble_sniffer alloc` → `[mem] ble_sniffer free` | 111,712 |

说明: 退出后 heap 数受 WiFi/BLE 驱动初始化状态影响，不能横向比较；这里以
`alloc`/`free` trace 作为释放证据。WPS/ARP/Hidden/Karma 旧代码仍产生
`wifi:timeout when WiFi un-init, type=4`(已有 `WiFi.disconnect(true,true)` 行为，非 B 组引入)。

## 服务回归(最终构建)

- 最终 build `559bbb9` OTA 刷入 `[ota] verify ok`；`BLE INFO heap=115372`。
- Host/contract 同前。
- C3 保持原固件 `0.7.2 build=68b2bf5`，`sta=Mark`，codebook 29 条(本轮未改 C3)。
- 本轮未在最终 build 上重跑 portal/BLE 控制信道；这些服务路径未受 cleanup 改动影响，
  div.54 的 C3 回归仍见上一条证据。

## Unverified / 未做

- 仅验证旧菜单功能**进入/退出与延迟缓冲区分配/释放**；未逐项做完整 UI 功能/视觉验收。
- 旧菜单外层退出路径可能仍有其他既有问题(例如 WPS/ARP 的 WiFi deinit 超时)，不在本轮范围。
- 未处理 WiFi 工具后 WiFi 驱动约 60 KB heap 常驻问题。
- 未上手机/Android/Watch 真机复测。
