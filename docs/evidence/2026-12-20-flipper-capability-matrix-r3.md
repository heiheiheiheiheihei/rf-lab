# 2026-12-20 · Flipper 零固件移植:ESP32-DIV V2 能力矩阵(round 3)

关联:[`../09-ref-flipper-port.md`](../09-ref-flipper-port.md) ·
[`2026-12-20-flipper-ble-c3.md`](2026-12-20-flipper-ble-c3.md)(本轮新增) ·
[`2026-12-20-flipper-capability-matrix-r2.md`](2026-12-20-flipper-capability-matrix-r2.md)(r2,旧值不改) ·
[`2026-12-20-flipper-capability-matrix.md`](2026-12-20-flipper-capability-matrix.md)(P0 初稿,旧值不改)

状态:**round 3(2026-12-20 C3 对端 BLE/WiFi 互测 + no-PSRAM BLE 内存修复)**。
本轮固件:`furi_esp32.bin` **3,007,744 B(`0x2DE500`,48.31% of `0x5F0000` 槽)**,sha256
**`86a01555587420ba0ef41d996318f70d7fb60f7191098f82c5aa4235e42bced4`**
(ESP-IDF v5.4.1,`FLIPPER_BOARD=esp32div`;相对 r2 `9296fd23…21eb`,3,007,904 B,
增加 BLE 延迟视图/no-PSRAM 跳过 SD UUID 表/64 KiB 堆预检/controller `INITED` deinit 泄漏修复)。
本表只更新状态与新增证据;r2 中未变化的条目保留 r2 口径。

## 1. Main 19

| # | 目录 | 固件内 | 状态(r3) | 证据 / 变更 |
|---|---|---|---|---|
| 1 | `archive` | 是 | **works** | 同 r2;未改动。 |
| 2 | `bad_usb` | 是 | **works(USB HID 主机捕获)** | 同 r2;见 [`usb-host`](2026-12-20-flipper-usb-host.md)。BLE HID 未验。 |
| 3 | `ble_spam` | 是 | **works/partial(BLE 空口已验证)** | 修复 no-PSRAM 下启动 BLE 栈 OOM 崩溃(延迟视图 + 跳过 SD UUID 表 + 64 KiB 堆预检/loader `LOADER_MIN_BLE_SPAM 64 KiB`)与停止后 ~30 KiB controller 泄漏(`INITED` 时 deinit)。**Walk**:扫描 32 设备上限,列出 C3 `RF-Lab-1B59`(-66 dBm),连接 C3 BLE MAC `50:78:7D:62:1B:5A` 成功,服务发现 **3 services**(Generic Access / Generic Attribute / C3 `5A3D0001-7C1F…`),MTU 200,断开后堆恢复(68,180→退出 82,860 B)。**Spam Apple Device Popup**:DIV 计数 172 包;C3 临时 BLE 扫描器空口捕获 **164 条** Apple 广播(`1EFF4C00071907…`,`type=1` 随机地址,RSSI -46~-57),覆盖 **27/27** Apple device ID。同一启动 2 轮 Spam+Walk+退出堆稳定(退出均 82,988 B)。未验:Pair Spam/Auto Walk/Tracker/Geiger/Airoha RACE、手机配对/串口数据交互;Bug 证据 [`ble-c3`](2026-12-20-flipper-ble-c3.md)。 |
| 4 | `clock_app` | 是 | **works** | 同 r2。 |
| 5 | `doom` | 否 | **no-HW** | 同 r2(需 PSRAM/I²S,不编入)。 |
| 6 | `esp_now` | 否 | **unverified** | 同 r2。 |
| 7 | `gpio` | 否 | **no-HW** | 同 r2。 |
| 8 | `ibutton` | 否 | **no-HW** | 同 r2。 |
| 9 | `infrared` | 是 | **partial** | 同 r2;IR 空口仍未验。 |
| 10 | `lfrfid` | 否 | **no-HW** | 同 r2。 |
| 11 | `nfc` | 否 | **no-HW** | 同 r2。 |
| 12 | `nrf24` | 是 | **partial(#2↔#3 空口环路已验)** | 同 r2;见 [`nrf24-loop`](2026-12-20-flipper-nrf24-loop.md)。 |
| 13 | `onewire` | 否 | **no-HW** | 同 r2。 |
| 14 | `streaming` | 否 | **no-HW** | 同 r2(no-PSRAM 排除)。 |
| 15 | `subghz` | 是 | **partial(主体 works;Bruteforce 发射已验)** | 同 r2;见 [`bruteforce`](2026-12-20-flipper-subghz-bruteforce.md)。其它协议/TPMS/多键/Jammer 实效未验。 |
| 16 | `subghz_remote` | 否 | **unverified** | 同 r2。 |
| 17 | `u2f` | 是 | **partial(枚举 + INIT/PING 通过)** | 同 r2;见 [`usb-host`](2026-12-20-flipper-usb-host.md)。REGISTER/AUTHENTICATE/浏览器未验。 |
| 18 | `wlan_app` | 是 | **partial(扫描 + STA 连接已验)** | 同 r2 扫描(14 AP,3 轮无泄漏);本轮 DIV `Select Wifi` 列出 16 AP(含 `RF-Lab-1B59`),用 SD 保存密码文件连接 C3 AP 成功:WPA2-PSK、bssid `50:78:7D:62:1B:59`、ch2、IP `192.168.4.2`、gw `192.168.4.1`、SNTP started;进入 `Network Scan / ARP Scan` 界面(BACK 重连 reason=8 后重新拿 IP 192.168.4.2);C3 侧 `clients=0→1`(实时观察)。未验:ARP/端口/网络扫描结果、攻击场景、WebFS、OTA、掉线回退;见 [`ble-c3`](2026-12-20-flipper-ble-c3.md)。 |
| 19 | `wolf3d` | 否 | **no-HW** | 同 r2。 |

## 2. System 6 与其他

| 项 | 状态 | 说明 |
|---|---|---|
| `js_app` | **partial** | 同 r2。 |
| `ota_updater` | **partial** | 同 r2;真实更新未验。 |
| `find_my_flipper`/`hid_app`/`snake_game`/`updater` | **unverified** | 同 r2。 |
| `about`/settings 系列 | **works(裁剪后)** | 同 r2。 |
| 锁屏菜单 | **works** | Enable/Disable Bluetooth、Enable/Disable WiFi、qFlipper、USB-Storage、Web-Filesystem。本轮验证 `Enable Bluetooth` → BLE 串口广播被 C3 扫描器捕获:`Flipper Spark`,MAC `80:45:6b:43:c1:e6`,ADV `020106030380300E09…`(Flags + UUID **0x3080** + Complete Local Name),3 次捕获;`Disable Bluetooth` 后 `advertising stopped`/`BLE stack stopped`,RPC 正常。 |
| USB-Storage | **works(主机只读验证)** | 同 r2;写入/物理退出未验。 |

## 3. 仍未验 / 需要人工或外部对端(下一批)

- 物理项:XPT2046 触摸轴/阈值/手势、长按 SELECT=Back 手感、蜂鸣器/WS2812、
  RF Spectrum 彩色画面目视、物理电源键/深睡唤醒。
- 外部对端/人工:IR 学习/发射空口(需遥控器/接收管)、BLE 手机配对/串口数据交互/BLE HID、
  Sub-GHz Princeton 之外协议族/TPMS/多键遥控/Jammer 实效、NFC/125 kHz/iButton/I²S(硬件缺口)。
- 软件未验路径:Ble Spam 其它场景(Pair Spam/Auto Walk/Tracker/Geiger/Airoha RACE)、
  `wlan` 攻击场景/WebFS 文件传输/OTA 下载/掉线回退、BadUSB 向真实桌面窗口注入与 BLE HID、
  U2F REGISTER/AUTHENTICATE/浏览器、USB-Storage 主机写入与物理退出、外部 `.fap`/mJS、
  72 h 老化、GPL-3.0 清理。
- 30 min soak:本轮未重跑;r2 的 30 min soak 结果保留:
  **1808.3 s / 196 轮 / 392 次启动 / 49 次菜单检查,RPC 失败 0、短截屏 0、日志错误 0**;
  heap 启动最低 83,032 B / 停止最低 78,088 B;见
  [`2026-12-20-flipper-round2-soak30.md`](2026-12-20-flipper-round2-soak30.md)。
  本轮新增 BLE 定向回归:同一启动 2 轮 Spam+Walk 后退出 free 均 82,988 B、无泄漏/panic。
