# 2026-12-20 · Flipper 零固件移植:ESP32-DIV V2 能力矩阵(P0 初稿)

关联:[`../09-ref-flipper-port.md`](../09-ref-flipper-port.md) ·
[`2026-12-20-flipper-p0-scope-memory.md`](2026-12-20-flipper-p0-scope-memory.md) ·
[`../02-plan.md`](../02-plan.md) §5.10

状态:**初稿(2026-12-20),待操作者确认**。范围按上游目录计数:**main 19 + system 6**,另列
当前编译进固件的 settings/示例应用。状态口径:

- **works**:在当前硬件 + 当前固件上完成上机闭环(有 Device 日志/截图/对端证据);
- **partial**:应用可启动/主要界面或部分功能上机通过,但仍有硬件/对端/语义未验证项;
- **no-HW**:ESP32-DIV V2 当前不外接模块时缺少对应硬件(2026-12-19 拍板:应用不进菜单);
- **unverified**:硬件存在但应用未编译/未接入或本轮未上机验证(不写成可用)。

本轮固件:修前 `furi_esp32.bin` 2,610,944 B / `0x27D700`(41.94% of `0x5F0000`),
sha256 `1d03b912e97b7805a10bb43c783c7ccb221609e3db25601f0a04db321e8bf510`;
首轮 30 min soak 发现 JS Runner 退出竞态后修复 `js_app.c`(先 `view_dispatcher_remove_view`
再 `view_free`),终版同尺寸 sha256
`4fb52f2ce6ef401a1ffe4b0fd8219b3e07afe73a0bcbdfadeec121f64fd2f458`
(见 [`2026-12-20-flipper-p0-soak30.md`](2026-12-20-flipper-p0-soak30.md))。
(ESP-IDF v5.4.1,`FLIPPER_BOARD=esp32div`)。上机通过原生 USB qFlipper RPC +
CP2102 UART0 日志采集完成;所有“works/partial”均至少有过一次 Device `app_start` →
运行/截图 → 返回桌面,且无 panic/Out of Memory。

## 1. Main 19(上游 `applications/main/*`)

| # | 上游目录 | 固件内 | 状态 | Device 证据 / 说明 |
|---|---|---|---|---|
| 1 | `archive` | 是(`archive`) | **works** | RPC 启动/退出;文件浏览器显示 `/int`、`apps`、`apps_assets`、`apps_data`、`asset_packs` 等;菜单 “Apps” 入口可达;见 app-sweep 日志。FAP 执行仍属 P3。 |
| 2 | `bad_usb` | 是(`bad_usb`,菜单 Bad USB) | **partial** | 菜单启动/退出/截图通过;USB 仅打开菜单不占用端口。脚本→USB HID 注入未闭环(当前 USB 被 qFlipper RPC 占用,脚本屏幕会报 USB busy;需下一批用物理按键+主机 HID 观察)。 |
| 3 | `ble_spam` | 是(`ble_spam`,菜单 Bluetooth) | **partial** | 菜单启动/退出、BLE 协议栈按需启动、`.bt.settings` 不被改写;启动 Spam 实际广播与主机/BLE 对端未验(本机无 BT 适配器)。 |
| 4 | `clock_app` | 是(`clock`) | **works** | 时钟界面启动、走时、返回桌面;时间为 RTC 默认 `00:00:xx / 01-01-1970`(未校时)。 |
| 5 | `doom` | 否 | **no-HW** | 需要 PSRAM + I²S 扬声器/大内存;`fam_config.py` 不编入,FAP 也不在当前范围。 |
| 6 | `esp_now` | 否 | **unverified** | 未编入 `esp32div` no-PSRAM 构建;WiFi 服务本身可启(锁屏 Enable WiFi 实测 STA 启动),ESP-NOW 菜单/主体未验。 |
| 7 | `gpio` | 否 | **no-HW** | 当前板无 Flipper 式外露 GPIO 排针(引脚被 LCD/SD/CC1101/NRF24/IR 占用);上游已从通用构建移除。 |
| 8 | `ibutton` | 否 | **no-HW** | 无 1-Wire 触点硬件(2026-12-19 拍板不外接);不编入、不进菜单。 |
| 9 | `infrared` | 是(`infrared`) | **partial** | 主菜单/Universal Remotes(TVs/Audio/Projectors/LEDs)/Learn/Saved 可达,启动/退出无错;NRF24 退出后仍可打开(14/21 引脚回归)。实际 IR 学习/发射空口需遥控器/接收对端,下一批人工确认。 |
| 10 | `lfrfid` | 否 | **no-HW** | 无 125 kHz RFID 硬件(拍板不外接);不编入、不进菜单。 |
| 11 | `nfc` | 否 | **no-HW** | 无 PN532/ST25R3916(拍板不外接);`_boards_without_nfc` 排除。 |
| 12 | `nrf24` | 是(`nrf24`) | **partial** | 修复三模块 CSN 争用后 #1(CE15/CSN4) probe 通过;Spectrum Analyzer 显示 0–40 通道活动柱(截图 [`nrf24-spectrum`](2026-12-20-flipper-nrf24-spectrum.png)),Jammer/MouseJacker 菜单可达。空口收发需第二颗 NRF24 对端(本固件只驱动 #1),未验。 |
| 13 | `onewire` | 否 | **no-HW** | 无 1-Wire 硬件;不编入。 |
| 14 | `streaming` | 否 | **no-HW** | 需要 PSRAM + I²S 音频/DLNA 缓冲;no-PSRAM 排除。 |
| 15 | `subghz` | 是(`subghz`) | **partial(主体 works)** | 已验:Princeton 315/433.92 与 C3 双向读/发;Saved 回放;Frequency Analyzer;Read RAW 315 抓取/保存/回放;RF Spectrum(本轮改为内部 RAM 条带渲染,启动+首扫+返回菜单通过);Playlist 两项(433+315)被 C3 收到 `RX id=1/21`;Jammer 启停(`Jamming on 315000000 Hz`);Bruteforce 4.0 菜单可达;Read RAW 433.92 捕获/保存/回放通过(5,052 samples,C3 回放解 `RX id=1 band=433M code=5555034B`,见 [`readraw-433`](2026-12-20-flipper-readraw-433.md))。未验:Princeton 之外协议族、Playlist 语音/更多文件、Jammer 对他端的实际压制、Bruteforce 攻击发射、TPMS/多键遥控。 |
| 16 | `subghz_remote` | 否 | **unverified** | 外部 FAP/未编入当前菜单;未上机。 |
| 17 | `u2f` | 否 | **unverified** | 原生 USB 硬件存在,但 `fam_config.py` 的 `_boards_with_u2f` 未包含 `esp32div`,未编入/未验;列入 P1 USB 项。 |
| 18 | `wlan_app` | 否(仅 WiFi 服务) | **partial** | `wlan` 应用因无 PSRAM(~150 KB 静态缓冲)未编入,Web-Filesystem/Update Firmware 入口已在菜单隐藏;WiFi 服务本身可用:锁屏 `Enable WiFi` 实测 `WiFi started (STA)`、`wlan_hal` 日志正常,RPC 仍可 ping(heap 48,036 B)。 |
| 19 | `wolf3d` | 否 | **no-HW** | 同 Doom:需要 PSRAM/I²S;不编入。 |

## 2. System 6(上游 `applications/system/*`)

| # | 上游目录 | 固件内 | 状态 | Device 证据 / 说明 |
|---|---|---|---|---|
| 1 | `find_my_flipper` | 否 | **unverified** | 外部 FAP;BLE 硬件存在但未编入/未验。 |
| 2 | `hid_app` | 否 | **unverified** | 外部 FAP(USB Keyboard & Mouse / Bluetooth Remote);未编入/未验;BLE USB HID 基础能力存在。 |
| 3 | `js_app` | 是(`js_app`) | **partial** | JS Runner 文件浏览器可进/可退(截图见 sweep),启动/退出 0;首轮 soak 发现退出时 `js_app_free()` 先释放 console/loading view 再从 ViewDispatcher 摘除,与 GUI 重绘并发出 UAF(CacheError);已改为先 `view_dispatcher_remove_view` 再释放,80 轮专项 + 30 min soak 回归通过;实际 `.js` 脚本执行未验,`js_serial/gpio/i2c/spi` 绑定上游仍缺。 |
| 4 | `ota_updater` | 是(`ota_updater`) | **partial** | 可启动/退出,无固件文件时显示明确 `Firmware update failed / Firmware file missing / Press Back to exit`;真实固件更新流程未验。 |
| 5 | `snake_game` | 否 | **unverified** | 外部 FAP;显示/按键硬件具备,但 FAP 未为 Xtensa 编译;P3。 |
| 6 | `updater` | 否 | **unverified** | 旧系统更新器未编入;当前走 OTA Updater。 |

## 3. 其他已编译应用(settings/system/示例)

| 应用 | 状态 | 说明 |
|---|---|---|
| `about` / `bt_settings` / `spoofing_settings` / `passport` | **works** | 启动/退出、截图通过(Passport 显示 Spark/Mood/Level;Bluetooth 设置 OFF/ON 读写正常)。 |
| `power_settings` | **works(裁剪后)** | 无电池板隐藏 Battery Info/Limit Charge;保留 Reboot / Power OFF / Auto PowerOff / Off Mode / Auto Light Sleep 等;Reboot/Power OFF 的深睡副作用未在本轮长测。 |
| `storage_settings` / `desktop_settings` / `notification_settings` / `interface_settings` | **works(裁剪后)** | 菜单实际走 loader_menu 内置 Interface(Graphics/Main Menu/Lock Screen/Status Bar);Status Bar 隐藏 Battery Icon;各页可进可退,无电池假入口。 |
| `example_apps_data` / `example_apps_assets` / `example_number_input` | **partial** | 可启动/退出;`example_apps_assets` 报告 `/assets/test_asset.txt` 等缺失(示例资产未随 SD 上传),不影响菜单应用。 |

## 4. 构建/菜单现状(本轮核实)

- 主菜单(loader_menu):`Settings`、`Apps`、`Sub-GHz`、`Infrared`、`NRF 2.4GHz`、
  `Bluetooth`(ble_spam)、`Bad USB`、`Clock`(加自定义添加项)。
- 设置:About、Bluetooth、Spoofing Options、Passport、Power、Storage、Desktop、
  Sound & Display、Interface。**无 Update Firmware**(原入口启动未编入的 `wlan` 应用)。
- 锁屏菜单:Enable/Disable Bluetooth、Enable/Disable WiFi、qFlipper、USB-Storage、
  Mesh Clients。**无 Web-Filesystem**(原入口启动未编入的 `wlan`);WebFS/Mesh 的
  后续去留见 P1 WiFi 项。
- 已确认不存在的假入口:桌面状态栏电量 100%、Interface→Status Bar→Battery Icon、
  Power→Battery Info/Limit Charge。桌面截图 [`desktop-nobatt`](2026-12-20-flipper-p0-desktop-nobatt.png)、
  [`statusbar`](2026-12-20-flipper-p0-statusbar.png)、[`power`](2026-12-20-flipper-p0-power.png)、
  [`settings`](2026-12-20-flipper-p0-settings.png)、[`lockmenu`](2026-12-20-flipper-p0-lockmenu.png)。

## 5. 未覆盖 / 下一批(需要人工或对端)

- 实物触屏 XPT2046 校准/手势、长按 SELECT=Back 手感、蜂鸣器/WS2812、物理电源键/深睡唤醒;
- IR 有无遥控器/接收管空口;NRF24 与第二颗 NRF24 的空口;BLE 手机/主机配对;
- BadUSB/U2F/USB-Storage 的端到端主机侧行为(需物理按键或释放 qFlipper USB);
- Sub-GHz 其它协议族/TPMS/多键遥控/Jammer 实效;
- WiFi `wlan` 应用无 PSRAM 裁剪与 SD 流式(当前只验了 WiFi 服务开关);
- 外部 FAP/mJS、更新/回滚、72 h 老化、GPL-3.0 清理。

原始日志:[`2026-12-20-flipper-p0-verify.log`](2026-12-20-flipper-p0-verify.log)(修前固件综合验证)、
[`2026-12-20-flipper-p0-app-sweep.log`](2026-12-20-flipper-p0-app-sweep.log)(21 个内置应用扫测)、
[`2026-12-20-flipper-p0-soak30.md`](2026-12-20-flipper-p0-soak30.md)(JS 竞态修复 + 专项压力 + 终版 30 min soak)、
[`2026-12-20-flipper-readraw-433.md`](2026-12-20-flipper-readraw-433.md)(Read RAW 433.92 闭环)。
