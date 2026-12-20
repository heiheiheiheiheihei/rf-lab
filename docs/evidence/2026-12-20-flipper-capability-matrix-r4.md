# 2026-12-20 · Flipper 零固件移植:ESP32-DIV V2 能力矩阵(round 4)

关联:[`../09-ref-flipper-port.md`](../09-ref-flipper-port.md) ·
[`2026-12-20-flipper-blehid-wifi-spam.md`](2026-12-20-flipper-blehid-wifi-spam.md)(本轮新增) ·
[`2026-12-20-flipper-capability-matrix-r3.md`](2026-12-20-flipper-capability-matrix-r3.md)(r3,旧值不改) ·
[`2026-12-20-flipper-ble-c3.md`](2026-12-20-flipper-ble-c3.md)(r3 证据) ·
[`2026-12-20-flipper-capability-matrix-r2.md`](2026-12-20-flipper-capability-matrix-r2.md)(r2,旧值不改)

状态:**round 4(2026-12-20 BLE HID / BLE Spam 全攻击 / WiFi 攻击(SSID Spam、Deauth、
Evil Portal)与 no-PSRAM Evil Portal 堆/DHCP/TCP 修复)**。
本轮固件:`furi_esp32.bin` **3,007,088 B(`0x2DE270`,48.30% of `0x5F0000` 槽)**,sha256
**`b8f8dff457981bc478f40166079dfd2d9a34e0b9f0102dec46d926826ad209c7`**
(ESP-IDF v5.4.1,`FLIPPER_BOARD=esp32div`;相对 r3 `86a01555…ced4`,3,007,744 B)。
本表只更新状态与新增证据;未变化的条目保留 r3/r2 口径。

## 1. Main 19

| # | 目录 | 固件内 | 状态(r4) | 证据 / 变更 |
|---|---|---|---|---|
| 1 | `archive` | 是 | **works** | 同 r3;未改动。 |
| 2 | `bad_usb` | 是 | **works(USB HID 主机捕获 + BLE HID 已验)** | USB HID 同 r3;本轮 BLE HID(BadUSB BLE 模式,C3 ESP-HID 主机):自定义广播 `DIV-HID3`/MAC `50:78:7d:62:1b:5c`,LE SC Numeric Comparison `sec_level=0x4` 配对成功,收到 **15 条 HIDIN** 报告(`rflab`+Enter,Consumer/Mouse 零报告)。修:`BT_GATT_MAX_SR_ATTRIBUTES=40`(原 20 导致 HID 属性表创建静默失败)、`ble_profile_hid_ext_start()` 应用 profile 参数、BadUSB 延迟视图、退出 BLE 停栈清泄漏。**限制**:RPC/bridge 活跃时堆不足配对超时 `0x66`,需关闭 RPC/独立运行;仅 C3 主机,非手机/PC。见 [`blehid-wifi-spam`](2026-12-20-flipper-blehid-wifi-spam.md)。 |
| 3 | `ble_spam` | 是 | **works/partial(Spam 10 攻击空口已验)** | r3 Walk/Apple Popup 保留;本轮同一启动依次跑 10 种 Spam:Apple Device Popup/Action Modal/NotYourDevice、Google FastPair、MS SwiftPair、Samsung Buds/Watch、Xiaomi QuickConnect、Pair Spam、Pair Spam Rickroll;DIV 每项 74–81 包、HAL 停止后 free 稳定 78,980 B、退出 free 90,036/min 14,672;C3 NimBLE 扫描器聚合捕获 `apple_device=74,apple_action=75,fastpair=76,swiftpair=75,samsung_buds=73,samsung_watch=76,xiaomi=76,pair_spam_name=346,other=157`;Pair Spam 名称逐周期变化(`Your Sister's Apple Watch`/`Mom's iPad`/`Never Gonna Give You Up` 等)。未验:Walk/Auto Walk/Tracker(Geiger)/Airoha RACE、手机实际弹窗/配对。见 [`blehid-wifi-spam`](2026-12-20-flipper-blehid-wifi-spam.md)。 |
| 4 | `clock_app` | 是 | **works** | 同 r3。 |
| 5 | `doom` | 否 | **no-HW** | 同 r3(需 PSRAM/I²S,不编入)。 |
| 6 | `esp_now` | 否 | **unverified** | 同 r3。 |
| 7 | `gpio` | 否 | **no-HW** | 同 r3。 |
| 8 | `ibutton` | 否 | **no-HW** | 同 r3。 |
| 9 | `infrared` | 是 | **partial** | 同 r3;IR 空口仍未验。 |
| 10 | `lfrfid` | 否 | **no-HW** | 同 r3。 |
| 11 | `nfc` | 否 | **no-HW** | 同 r3。 |
| 12 | `nrf24` | 是 | **partial(#2↔#3 空口环路已验)** | 同 r3;见 [`nrf24-loop`](2026-12-20-flipper-nrf24-loop.md)。 |
| 13 | `onewire` | 否 | **no-HW** | 同 r3。 |
| 14 | `streaming` | 否 | **no-HW** | 同 r3(no-PSRAM 排除)。 |
| 15 | `subghz` | 是 | **partial(主体 works;Bruteforce 发射已验)** | 同 r3;见 [`bruteforce`](2026-12-20-flipper-subghz-bruteforce.md)。其它协议/TPMS/多键/Jammer 实效未验。 |
| 16 | `subghz_remote` | 否 | **unverified** | 同 r3。 |
| 17 | `u2f` | 是 | **partial(枚举 + INIT/PING 通过)** | 同 r3;见 [`usb-host`](2026-12-20-flipper-usb-host.md)。REGISTER/AUTHENTICATE/浏览器未验。 |
| 18 | `wlan_app` | 是 | **partial(扫描/STA + SSID Spam/定向 Deauth/Evil Portal 已验)** | r3 扫描/STA 连接保留;本轮:① **SSID Spam Funny**:屏幕 `Frames: 1101`,C3 monitor 30 s 抓到 149 个不同假 SSID/402 beacon(跨 ch1/3/4/5/7/9/10/11);② **定向 Deauth**:C3 AP `DIV-TEST-AP` ch1,长按 OK 约 5 s,DIV `frames=1942`,C3 monitor 增量 `deauth=963/disassoc=961`(reason 0x01/04/06/07/08/0a/0d/0f/12/28,RSSI -52/-53);③ **Evil Portal**:AP 192.168.4.1/24、DHCP 分配 192.168.4.2、DNS hijack(example.com→192.168.4.1)、GET `/` 200 3,733 B 完整 HTML、POST `/post` 捕获 `lab@test.local / ***` 并返回 3,704 B、`/generate_204`→302 全部通过;C3 侧 3,843/3,814/123 B 完整响应。修:no-PSRAM DNS cache 20 KiB 跳过 + DNS/HTTP 栈迁 RTC RAM + 自建 raw-socket HTTP(替代 esp_http_server,避免 DMA-capable 堆耗尽导致 DHCP 不回应/body 发不出)+ TCP buffer 调优 + SDUP lazy RX ring。未验:Smart Deauth/Deauth All/SAE Flood/Handshake/ARP/端口扫描/WebFS/OTA/掉线回退/Router verify/Karma/Bridge/DHCP option 114/真机 captive portal。见 [`blehid-wifi-spam`](2026-12-20-flipper-blehid-wifi-spam.md)。 |
| 19 | `wolf3d` | 否 | **no-HW** | 同 r3。 |

## 2. System 6 与其他

| 项 | 状态 | 说明 |
|---|---|---|
| `js_app` | **partial** | 同 r3。 |
| `ota_updater` | **partial** | 同 r3;真实更新未验。 |
| `find_my_flipper`/`hid_app`/`snake_game`/`updater` | **unverified** | 同 r3。 |
| `about`/settings 系列 | **works(裁剪后)** | 同 r3。 |
| 锁屏菜单 | **works** | 同 r3(Enable/Disable Bluetooth、WiFi、qFlipper、USB-Storage、Web-Filesystem);`Flipper Spark` UUID 0x3080 广播捕获证据保留。 |
| USB-Storage | **works(主机只读验证)** | 同 r3;写入/物理退出未验。 |
| RPC/截屏流低堆保护 | **works(本轮新增 guard)** | 截屏流启动要求内部 free≥12 KiB 且 largest≥6 KiB,不足返回 `PB_CommandStatus_ERROR`(Evil Portal 运行时 free≈8–10 KiB / largest≈6–8 KiB,guard 拒绝而未崩溃);正常桌面/应用下截屏流仍工作。 |
| SDUP 上传(`SdUpload` 任务) | **works(本轮回归)** | UART RX ring 改为 idle 1024 B / session 8192 B 后,上传 `/ext/sdup_test.txt`(44 B)CRC/大小校验通过,RPC 读回一致;空闲多释放约 7 KiB 内部堆。 |

## 3. 仍未验 / 需要人工或外部对端(下一批)

- 物理项:XPT2046 触摸轴/阈值/手势、长按 SELECT=Back 手感、蜂鸣器/WS2812、
  RF Spectrum 彩色画面目视、物理电源键/深睡唤醒。
- 外部对端/人工:IR 学习/发射空口(需遥控器/接收管)、BLE 手机/PC 配对与 BLE HID 真机、
  BLE 串口 GATT 数据交互、BLE Spam 手机实际弹窗、Sub-GHz Princeton 之外协议族/TPMS/
  多键遥控/Jammer 实效、NFC/125 kHz/iButton/I²S(硬件缺口)。
- 软件未验路径:Ble Spam 的 Walk 之外的 Auto Walk/Tracker(Geiger)/Airoha RACE;
  `wlan` 的 Smart Deauth/Deauth All/SAE Flood/Handshake Capture/ARP/端口/网络扫描实际结果、
  WebFS 传输、OTA 下载、STA 掉线回退、Evil Portal Router verify/Karma/Bridge/option114/
  真机 captive portal 弹窗;BLE HID 在 RPC 活跃时的配对;BadUSB 向真实桌面窗口注入;
  U2F REGISTER/AUTHENTICATE/浏览器;USB-Storage 主机写入与物理退出;外部 `.fap`/mJS;
  72 h 老化;GPL-3.0 清理。
- 30 min soak:本轮未重跑;round 2 的 30 min soak 结果保留(1808.3 s / 196 轮 / 392 次启动 /
  49 次菜单检查,RPC 失败 0、短截屏 0、日志错误 0;heap 启动最低 83,032 B / 停止最低
  78,088 B,见 [`2026-12-20-flipper-round2-soak30.md`](2026-12-20-flipper-round2-soak30.md))。
- 本轮定向回归:BLE Spam 同一启动 10 攻击 HAL 栈 free 稳定 78,980 B、退出 90,036 B;
  Evil Portal 3 次请求后 free≈10,000 B、退出 72,568 B;Deauth 退出 72,804 B;SSID Spam
  退出 72,632 B;无 panic/OOM/栈溢出。
