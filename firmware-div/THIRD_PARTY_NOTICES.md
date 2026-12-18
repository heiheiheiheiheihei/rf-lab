# 第三方声明 — firmware-div

本目录含上游 **cifertech/ESP32-DIV v1.7.2**(MIT)。上游许可见
`LICENSE-ESP32-DIV.txt`;下列依赖由 PlatformIO 按 `platformio.ini` 安装,许可以各包为准。

| 依赖 | 版本(pin) | 许可(registry/源) | 影响 |
|---|---|---|---|
| ESP32-DIV 上游 | v1.7.2 / 3e63057 | MIT | 保留版权与许可声明 |
| SmartRC-CC1101-Driver-Lib | 2.5.7(vendored) | MIT(上游声明) | 无 copyleft |
| TFT_eSPI | 2.5.43 | FreeBSD(库头声明) | 保留声明 |
| NimBLE-Arduino | 1.4.2 | Apache-2.0 | 保留 NOTICE |
| IRremoteESP8266 | 2.8.6 | LGPL-2.1 | 动态/静态链接义务;公开分发需提供源码或可重链接形式 |
| PCF8574 library | 2.3.1 | 待核(registry 未标) | 公开分发前逐文件确认 |
| XPT2046_Touchscreen | 1.4 | 待核(registry 未标) | 同上 |
| RF24 | 1.4.11 | **GPL-2.0-only** | 链接即覆盖合并固件;公开分发必须提供对应源码 |
| rc-switch | 2.6.4 | 待核(registry 未标) | 同上 |
| arduinoFFT | 1.9.0 | **GPL-3.0** | 与 GPL-2.0-only 的 RF24 **不兼容** |
| ArduinoJson | 6.18.0 | MIT | 无 copyleft |
| Adafruit PN532 | 1.3.4 | 待核(BSD 系) | 公开分发前确认 |
| Flipper Zero firmware (`lib/subghz` 子集) | pin `17eb22ca34c9d2e31964431523ceb989e8a7322b` | **GPL-3.0** | 2026-12-19 操作者批准在 `hw/esp32div` 直接复用;私有自用可行,公开分发需整分支满足 GPL-3.0(并与 RF24 冲突一并解决)。见 `lib/flipper_subghz/README.md` |

## 已知许可冲突(R2 发现,必须先解决才能公开分发)

**RF24 = GPL-2.0-only** 与 **arduinoFFT = GPL-3.0** 不能同时链接后分发:GPL-2.0-only
与 GPL-3.0 互相不兼容。上游把两者都编进同一个二进制;RF-Lab 当前**没有 LICENSE**
(默认保留所有权利),私有自用不受影响,但对外发版前必须二选一或替换:

1. 替换 arduinoFFT(2.4G 频谱/WiFi 频谱只用到 FFT,可换 MIT/BSD 实现);
2. 或替换 RF24(GPL-2.0)为无 copyleft 的 2.4G 驱动;
3. 或整个仓库改为 GPL-3.0 兼容并满足 RF24 的 GPL-2.0 义务(不可行,因 GPL-2.0-only)。

> 这一条不阻塞 R2 本机构建与 R1 体检,但**阻塞公开 Release**(R11)。先记录,别让
> 「能编译」掩盖许可问题。

## Flipper Zero Sub-GHz 复用(2026-12-19,`hw/esp32div`)

`lib/flipper_subghz/` 直接引入 Flipper 固件 `lib/subghz` 的 36 个静态 OOK 协议与
blocks/registry(commit `17eb22ca34c9d2e31964431523ceb989e8a7322b`,GPL-3.0),
并带有最小兼容层与本地端口修复(`encoder.front` 初始化)。许可文本见
`lib/flipper_subghz/LICENSE-GPL-3.0.txt`;文件清单、排除项与接口见
`lib/flipper_subghz/README.md`。本轮未引入任何动态/滚动码协议,也未引入 Flipper 的
CC1101 HAL、RMT 或 UI。C3 主线(`master`)未包含该目录,仍是清洁室实现。

## ESP32-DIV bridge helper 复用(2026-12-19,`hw/esp32div`)

`div_svc_ble.cpp`/`div_svc_nrf.cpp`/`div_svc_wifi.cpp` 通过少量 bridge 函数复用已随
`firmware-div` 引入的 ESP32-DIV 上游(MIT)逻辑:BleSpoofer/Beacon 等 payload 构建、
MouseJack 分类/地址派生、HID 扫描码映射、deauth/probe/beacon 帧构建等。
`div_nrf_facts.h` 从上游抄录了频道/载荷常量(文件内注明来源)。另外把上游
`wifi.cpp` PacketMonitor 的 PCAP slot pool 从静态 `.bss` 改为按需 `malloc`(无 PSRAM
的 BLE+WiFi 构建需要释放约 24 KB heap)。这些改动仍属于
`LICENSE-ESP32-DIV.txt` 的 MIT 代码复用,未引入新的第三方许可。
