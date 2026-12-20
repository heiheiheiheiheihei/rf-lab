# 2026-12-20 · Flipper 零固件移植:ESP32-DIV V2 能力矩阵(round 2)

关联:[`../09-ref-flipper-port.md`](../09-ref-flipper-port.md) ·
[`2026-12-20-flipper-capability-matrix.md`](2026-12-20-flipper-capability-matrix.md)(P0 初稿,旧值不改) ·
[`2026-12-20-flipper-wlan-nopsram.md`](2026-12-20-flipper-wlan-nopsram.md) ·
[`2026-12-20-flipper-nrf24-loop.md`](2026-12-20-flipper-nrf24-loop.md) ·
[`2026-12-20-flipper-usb-host.md`](2026-12-20-flipper-usb-host.md) ·
[`2026-12-20-flipper-subghz-bruteforce.md`](2026-12-20-flipper-subghz-bruteforce.md)

状态:**round 2(2026-12-20 自动项 2/3 推进)**。本表只更新状态与新增证据;上一版矩阵中
未复测的条目保留上一版口径(见上链)。本轮固件:`furi_esp32.bin` **3,007,904 B
(`0x2DE5A0`,48.31% of `0x5F0000` 槽)**, sha256
`9296fd235526d963434570f1562b40b3a22c4607eddf8f24fa7cee2925c921eb`
(ESP-IDF v5.4.1,`FLIPPER_BOARD=esp32div`)。相对 P0 终版 `4fb52f2c…f458`
(2,610,944 B)增量:wlan 裁剪版 + U2F 应用 + BadUSB bench `run:` 参数 +
`LOADER_MIN_WLAN` 预检 + NRF24 自检文件。

## 1. Main 19

| # | 目录 | 固件内 | 状态(r2) | 证据 / 变更 |
|---|---|---|---|---|
| 1 | `archive` | 是 | **works** | 同 P0;未改动。 |
| 2 | `bad_usb` | 是 | **works(USB HID 主机捕获)** | 新增 bench 参数 `run:<path>`(仅参数触发自动开始脚本;菜单流程不变);主机写 SD Duckyscript `DELAY 6000 / STRING rflab` → 枚举 `046d:c529` HID 键盘;`usbhid-dump`(detach 内核驱动)捕获 r/f/l/a/b 按下/抬起报告;复位后 RPC 正常。未验:向真实桌面窗口注入、BLE HID 模式、自定义 VID/PID/布局;见 [`usb-host`](2026-12-20-flipper-usb-host.md)。 |
| 3 | `ble_spam` | 是 | **partial** | 菜单启动/退出与按需 BLE 栈同 P0;实际 BLE 广播/主机配对仍缺主机 BT 适配器,未验。 |
| 4 | `clock_app` | 是 | **works** | 同 P0。 |
| 5 | `doom` | 否 | **no-HW** | 同 P0(需 PSRAM/I²S,不编入)。 |
| 6 | `esp_now` | 否 | **unverified** | 同 P0;WiFi 驱动可用但 ESP-NOW 未验。 |
| 7 | `gpio` | 否 | **no-HW** | 同 P0。 |
| 8 | `ibutton` | 否 | **no-HW** | 同 P0。 |
| 9 | `infrared` | 是 | **partial** | 菜单/Universal/Learn/Saved 可进可退;实际 IR 学习/发射空口仍需遥控器/接收对端,未验。 |
| 10 | `lfrfid` | 否 | **no-HW** | 同 P0。 |
| 11 | `nfc` | 否 | **no-HW** | 同 P0。 |
| 12 | `nrf24` | 是 | **partial(新增 #2↔#3 空口环路)** | 新增 `app_start("nrf24","selftest")`:三模块 SPI probe 均过;`#3→#2` 与 `#2→#3` 在 ch76/1Mbps/PA_MIN 下各 **20/20** 包收发且 32B payload 完全一致(AA+CRC 与 no-AA 均 20/20),PASS,退出 heap 恢复 83,236 B。GUI 应用(Spectrum/Jammer/MouseJacker 等)仍以 #1 为活动通道,本次未改;见 [`nrf24-loop`](2026-12-20-flipper-nrf24-loop.md)。 |
| 13 | `onewire` | 否 | **no-HW** | 同 P0。 |
| 14 | `streaming` | 否 | **no-HW** | 同 P0(no-PSRAM 排除)。 |
| 15 | `subghz` | 是 | **partial(主体 works;Bruteforce 发射已验)** | 同 P0:Princeton 315/433.92、Read RAW 315/433.92、Saved 回放、Freq Analyzer、Playlist、Jammer 启停、RF Spectrum。新增:**BruteForce 4.0 → PT2262 24bit 433MHz 实际发射**,UI `0022→0090/6561`,对端 C3 433M 收到 8 帧变化码 `00000350`…`01000350`(C3 YS 模块标 `bad frame`,未做协议闭环);见 [`bruteforce`](2026-12-20-flipper-subghz-bruteforce.md)。仍未验:其它协议族/TPMS/多键/Jammer 实效。 |
| 16 | `subghz_remote` | 否 | **unverified** | 同 P0。 |
| 17 | `u2f` | **是(本轮启用)** | **partial(枚举 + INIT/PING 通过)** | `fam_config.py` 的 `_boards_with_u2f` 加入 `esp32div`;`app_start("u2f")` → USB `0483:5741` HID(iInterface U2F),descriptor 符合 FIDO 64B in/out;hidraw INIT 返回 nonce 回显 + channel CID `0x1c944f96` + protocol ver 2/device 1.0.1/caps 0x1;PING 回显 `hello`;复位 RPC 正常。未验 REGISTER/AUTHENTICATE 用户确认流/浏览器;见 [`usb-host`](2026-12-20-flipper-usb-host.md)。 |
| 18 | `wlan_app` | **是(本轮裁剪编入)** | **partial(扫描/入口已验)** | 延迟视图 + 场景大数组堆化 + 表项上限收紧 + WiFi 缓冲最小化 + `LOADER_MIN_WLAN 40 KiB`;`Select Wifi` 真实 STA 扫描列出 14 AP(含 `Mark`/`RF-Lab-1B59`),截图与日志;3 轮打开/扫描/退出退出堆稳定 65,632 B 无逐轮泄漏;`webfs`/`update` 参数入口可进可退。未验:STA 连接(需密码)、攻击场景、WebFS 传输、OTA 下载;带 RPC 截屏流最低 free ~6 KB;见 [`wlan-nopsram`](2026-12-20-flipper-wlan-nopsram.md)。 |
| 19 | `wolf3d` | 否 | **no-HW** | 同 P0。 |

## 2. System 6 与其他

| 项 | 状态 | 说明 |
|---|---|---|
| `js_app` | **partial** | 同 P0:退出 UAF 修复、80 轮专项+30 min soak(旧终版)通过;实际 `.js` 执行/绑定未验。 |
| `ota_updater` | **partial** | 同 P0:可启动/退出,无文件明确报错;真实更新未验。 |
| `find_my_flipper`/`hid_app`/`snake_game`/`updater` | **unverified** | 同 P0(外部 FAP/未编入)。 |
| `about`/settings 系列 | **works(裁剪后)** | 同 P0;无电池假入口保持隐藏。 |
| 锁屏菜单 | **works** | Enable/Disable Bluetooth、Enable/Disable WiFi、qFlipper、USB-Storage、**Web-Filesystem(随 `BOARD_HAS_WLAN_APP=1` 恢复)**;本轮实测 USB-Storage 主机挂载;Web-Filesystem 参数流启动成功([`wlan-webfs`](2026-12-20-flipper-wlan-webfs.png))。 |
| USB-Storage | **works(主机只读验证)** | 锁屏菜单进入 → 主机 `usb-storage` 枚举 `Flipper ESP32 SD-Card` 15.9 GB,`/dev/sdb1` 只读挂载读回 RPC 写入标记文件一致;退出用 esptool 复位(RPC 已被场景主动停止;物理 Back 未验);见 [`usb-host`](2026-12-20-flipper-usb-host.md)。 |

## 3. 仍未验 / 需要人工或外部对端(下一批)

- 物理项:XPT2046 触摸轴/阈值/手势、长按 SELECT=Back 手感、蜂鸣器/WS2812、
  RF Spectrum 彩色画面目视、物理电源键/深睡唤醒。
- 外部对端/人工:IR 学习/发射空口(需遥控器/接收管)、BLE 广播/配对/串口(主机无 BT 适配器)、
  Sub-GHz Princeton 之外协议族/TPMS/多键遥控/Jammer 实效、NFC/125 kHz/iButton/I²S(硬件缺口)。
- 软件未验路径:wlan STA 连接(需 Wi-Fi 密码)/攻击/WebFS 文件传输/OTA 下载;
  BadUSB 向真实桌面窗口注入与 BLE HID;U2F REGISTER/AUTHENTICATE/浏览器;
  USB-Storage 主机写入与物理退出;外部 `.fap`/mJS、72 h 老化、GPL-3.0 清理。
- 本轮新增的 `wlan`、`u2f` 与 loader 预检/内存改动后的 30 min soak 已通过:
  **1808.3 s / 196 轮 / 392 次启动 / 49 次菜单检查,RPC 失败 0、短截屏 0、日志错误 0**;
  heap 启动最低 83,032 B / 停止最低 78,088 B;见
  [`2026-12-20-flipper-round2-soak30.md`](2026-12-20-flipper-round2-soak30.md)。
