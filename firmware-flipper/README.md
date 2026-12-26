# firmware-flipper — Flipper Zero 固件移植到 ESP32-DIV V2(🟢 主路线)

> 路线状态:**主路线(active,2026-12-19 起)**。其他路线(C3 固定码主线、DIV Arduino/Web
> `hw/esp32div`、Web/Android/Watch/uConsole/官网)暂时归档,见
> [`../docs/archive/README.md`](../docs/archive/README.md)。
> 计划/优先级在 [`../docs/02-plan.md`](../docs/02-plan.md) §5.10。

状态:**M0/M1/M2 已上机,M3 进行中;2026-12-20 round 4 完成 BLE HID、BLE Spam 10 攻击、
WiFi SSID Spam/定向 Deauth/Evil Portal 与 C3 对端互测,并修复 no-PSRAM Evil Portal
DMA 堆/DHCP/TCP 缺陷、RPC 低堆截屏保护与 SDUP lazy RX ring**。**2026-12-20 round 5 WIP(候选修复部分上机)**:沙箱与 `patches/0001-esp32div-board.patch` 含 3 处候选修复(RACE UUID `0x61`、Handshake 信道在 promiscuous 后重设+日志、Smart Deauth no-PSRAM 内存/启动顺序),已随 2026-12-26 镜像烧录;Smart Deauth scan 真机通过无 OOM,RACE/Handshake 仍待 C3 重测;`div-flipper-artifacts/furi_esp32.bin` 仍是 round 4 `b8f8dff4…09c7` 基线产物(新镜像另存 `hw-feedback-2026-12-26/`),进度与未验项见 [`../docs/evidence/2026-12-20-flipper-round5-wip.md`](../docs/evidence/2026-12-20-flipper-round5-wip.md)。**2026-12-26 板载硬件反馈(H1–H4)Build/Host PASS + 真机部分验证**:发现板载为 **4 颗 WS2812 链**(原 count=1 只亮 1 颗)并改为逐像素信号条(前 N 颗=1–4 级 RSSI/能量);无源蜂鸣器 Prompt/Signal(默认 Off)、屏幕 4 柱 RSSI/能量条与 dBm、Sound & Display 三项持久化;终版镜像含中文显示层(0002)与 829 条词条,`3,051,264 B` sha256 `9deb7657…4af4`,host 26 tests OK;真机确认设置中文/持久化、NRF24 自检 LED+蜂鸣器、Off 不亮不响、4 颗红灯/信号条/环境灯回红、BLE/WiFi/Sub-GHz 截屏、Smart Deauth scan 无 OOM;C3 未接入(空口/BLE Spam/WiFi 攻击/IR 的 LED 未验),300 s soak 结果见证据,30 min soak 待跑;产物在 `~/DSH/Dev/rf-lab/div-flipper-artifacts/hw-feedback-2026-12-26/`,见 [`../docs/evidence/2026-12-26-flipper-hardware-feedback.md`](../docs/evidence/2026-12-26-flipper-hardware-feedback.md)。M1 的整片备份、16 MB 双 OTA 重分区、烧录、
启动、SD 1 MHz 挂载与串口 SD 上传已完成;M2 发现 DIV 第二个 USB-C 为 **ESP32-S3 原生 USB**
(`303a:1001` USJ → 发 `qflipper\n` 切 TinyUSB composite `0483:5740`),已用
`div_rpc.py` 跑通 protobuf RPC、128×64 截屏流、按键注入、存储读写与内置应用
(Sub-GHz/Infrared/NRF24)启动/退出;并修复无 PSRAM 动画帧 OOM 与 BLE 56 KiB 占用
(默认 BLE 关,锁屏菜单按需开启);屏幕方向/颜色与 PCF 方向已实物确认,空闲熄屏全白
改为黑帧休眠(硬件 LEDK 有 R34 10R 旁路,背光无法完全关断;证据
[`../docs/evidence/2026-12-19-flipper-display-sleep.md`](../docs/evidence/2026-12-19-flipper-display-sleep.md);
用户现场确认休眠黑屏与按键恢复 [`confirm`](../docs/evidence/2026-12-19-flipper-display-sleep-confirm.md));
Sub-GHz Princeton 固定码 315/433.92 已与 C3 YS-RF34DL 双向互测通过
([`rf-c3`](../docs/evidence/2026-12-19-flipper-rf-c3-mutual.md),首次发射失败已修
`furi_hal_subghz.c` RMT payload 内部 RAM 问题);补测 GUI Saved 回放、Frequency Analyzer、
Read RAW 抓取/保存/回放通过([`rf-followup`](../docs/evidence/2026-12-19-flipper-rf-c3-followup.md));
SD 时钟已从 1 MHz 提到 **20 MHz**(IDF SDSPI 实测稳定,见
[`sd-20mhz`](../docs/evidence/2026-12-19-flipper-sd-20mhz.md))。
2026-12-20 P0 自动项(修前 `1d03b912…f510` / 终版 `4fb52f2c…f458`):无电池假 UI/死 `wlan` 入口裁剪、
loader 菜单启动前释放 ~24 KB、启动前 OOM 预检弹窗、BLE 关闭释放协议栈、21 个内置应用
扫测、RF Spectrum 内部 RAM 条带渲染、NRF24 #1 三模块去选通、Playlist/Jammer/Bruteforce
检查、JS Runner 退出竞态修复(先摘 view 再释放)、80 轮 JS 专项压力、30 min soak + heap floor、
能力矩阵初稿
([`p0-scope-memory`](../docs/evidence/2026-12-20-flipper-p0-scope-memory.md)、
[`p0-soak30`](../docs/evidence/2026-12-20-flipper-p0-soak30.md)、
[`capability-matrix`](../docs/evidence/2026-12-20-flipper-capability-matrix.md))。
2026-12-20 round 2(固件 `9296fd23…21eb`,3,007,904 B):`wlan` 延迟视图/堆化/最小 WiFi 缓冲
裁剪后 `Select Wifi` 真实 STA 扫描列出 14 AP、3 轮打开/扫描/退出堆稳定 65,632 B;NRF24 自检
`app_start("nrf24","selftest")` 在 #3↔#2 双向 20/20 包(ch76/1Mbps/PA_MIN,AA+CRC/no-AA 均通过);
USB-Storage 主机只读挂载读回标记文件;BadUSB `run:<path>` 自动运行脚本被主机 `usbhid-dump`
捕获 `rflab` HID 报告;U2F 启用并枚举 `0483:5741`,hidraw INIT/PING 通过;BruteForce PT2262
433M 实际发射被 C3 收到 8 帧(发射/码字步进,非协议闭环);30 min soak 通过(1808.3 s/196 轮/
392 次启动/49 次菜单检查,0 RPC 失败/0 短截屏/0 日志错误,heap 启动最低 83,032 B/停止最低
78,088 B)。证据见
[`wlan-nopsram`](../docs/evidence/2026-12-20-flipper-wlan-nopsram.md)、
[`nrf24-loop`](../docs/evidence/2026-12-20-flipper-nrf24-loop.md)、
[`usb-host`](../docs/evidence/2026-12-20-flipper-usb-host.md)、
[`subghz-bruteforce`](../docs/evidence/2026-12-20-flipper-subghz-bruteforce.md)、
[`round2-soak30`](../docs/evidence/2026-12-20-flipper-round2-soak30.md)、
[`capability-matrix-r2`](../docs/evidence/2026-12-20-flipper-capability-matrix-r2.md)。
2026-12-20 round 3(固件 `86a01555…ced4`,3,007,744 B):用 RF-Lab C3 做 BLE 外设/扫描器与
AP 对端——BLE Walk 扫描并连接 C3 GATT(`3 services`,MTU 200,Generic Access/Generic
Attribute/`5A3D0001-7C1F…`);BLE Spam Apple Device Popup 172 包被 C3 临时 BLE 扫描器空口
捕获 164 条(`1EFF4C00071907…`,27/27 Apple device ID,RSSI -46~-57);Flipper BLE 串口广播
`Flipper Spark`(UUID `0x3080`)被 C3 捕获 3 次;`wlan` STA 通过 SD 保存密码连接 C3 AP
(WPA2,IP 192.168.4.2,gw 192.168.4.1)。同时修复 no-PSRAM BLE 启动 OOM 崩溃(延迟视图/跳过
SD UUID 表/64 KiB 预检/loader 阈值 64 KiB)与 controller `INITED` deinit ~30 KiB 泄漏(同
一启动 2 轮 Spam+Walk 退出 free 82,988 B 稳定);C3 4 MiB 备份写回并 verify OK。证据
[`ble-c3`](../docs/evidence/2026-12-20-flipper-ble-c3.md)、
[`capability-matrix-r3`](../docs/evidence/2026-12-20-flipper-capability-matrix-r3.md)。
2026-12-20 round 4(固件 `b8f8dff4…09c7`,3,007,088 B):BLE HID(BadUSB BLE 模式自定义
`DIV-HID3`/MAC `50:78:7d:62:1b:5c`,C3 ESP-HID 主机 LE SC Numeric Comparison 配对
`sec_level=0x4`,收到 15 条 HIDIN 报告 `rflab`+Enter、Consumer/Mouse 零报告;限制:
qFlipper RPC/bridge 活跃时堆不足 SMP 超时 `0x66`,需关闭 RPC/独立运行;修
`BT_GATT_MAX_SR_ATTRIBUTES=40`、`ble_hid_ext_profile` 参数、BadUSB 延迟视图、退出停栈泄漏);
BLE Spam 10 攻击(Apple Popup/Action/NotYourDevice、FastPair、SwiftPair、Samsung Buds/Watch、
Xiaomi、Pair Spam、Pair Rickroll)被 C3 NimBLE 扫描器空口捕获,每项 74–81 包、
HAL 停止后 free=78,980 B 稳定、退出 90,036 B;WiFi SSID Spam `Frames 1101`(C3 30 s
149 个不同假 SSID/402 beacon)、定向 Deauth(长按 OK ~5 s,DIV `frames=1942`,C3
`deauth=963/disassoc=961`)、Evil Portal(AP 192.168.4.1/24、DHCP→192.168.4.2、DNS hijack、
GET `/` 200 3,733 B 完整 HTML、POST `/post` 捕获 `lab@test.local / ***` 并返回 3,704 B、
`/generate_204`→302;修 no-PSRAM 20 KiB DNS cache 跳过、DNS/HTTP 栈迁 RTC RAM、raw-socket
HTTP 服务器解决 DMA-capable 堆耗尽导致 DHCP `udp_sendto -1`/TCP body `ESP_ERR_NO_MEM`、
AP 改回默认 192.168.4.1 且未设 DHCP option 114);RPC 截屏流低堆 guard(返回 ERROR 不崩溃);
SDUP lazy RX ring 上传回归通过;C3 4 MiB 备份恢复 verify OK。证据
[`blehid-wifi-spam`](../docs/evidence/2026-12-20-flipper-blehid-wifi-spam.md)、
[`capability-matrix-r4`](../docs/evidence/2026-12-20-flipper-capability-matrix-r4.md)。
XPT2046 触摸、长按 Back、蜂鸣器/WS2812、IR 空口、BLE 手机/PC 配对与串口数据、BLE Spam
Walk/Auto Walk/Tracker/Geiger/Airoha RACE、WiFi Smart Deauth/Deauth All/SAE Flood/
Handshake/ARP/端口扫描/WebFS/OTA/掉线回退、Evil Portal Router verify/Karma/Bridge/真机
captive portal、BadUSB 真实桌面注入、U2F REGISTER/AUTHENTICATE 等仍待验。
目标:按“全量吸收 Flipper Zero 功能与交互”方向,以社区移植
[Bacondude117/Flipper32](https://github.com/Bacondude117/Flipper32)
(Sor3nt/Flipper-Zero-ESP32-Port 的活跃续作,**GPL-3.0**)为基座,
把 ESP32-DIV V2.0 作为新 board target 接进去。

> 方案、范围、硬件映射与验收口径见
> [`../docs/09-ref-flipper-port.md`](../docs/09-ref-flipper-port.md)。
> 上游源码**不整包 vendored**(180 MB,含 SD 资产/字体大文件):本目录只保留
> overlay(新文件)+ patch(对上游文件的改动)+ 拉取/应用脚本,上游 commit 锁定在
> `e420310605410aa951ab03d65a410cc7aedb7277`。

## 目录

| 路径 | 作用 |
|---|---|
| `fetch_upstream.sh` | 按 pin 拉取 Flipper32 到 `~/DSH/Dev/flipper32-div`(仓库外构建沙箱) |
| `apply.sh` | 把 `overlay/` + `patches/*.patch`(按文件名顺序)应用到沙箱,幂等 |
| `build_div.sh` | 检查 IDF v5.4.1 → fetch/apply → `idf.py -B <build_dir> -DFLIPPER_BOARD=esp32div ... build` → 校验产物与 app 槽上限并打印 sha256 |
| `flash_div.py` | 备份/校验/恢复/全量烧录工具:先 16 MiB 备份+sha256,再写 bootloader/分区表/app 并擦 otadata;`tests/test_flash_div.py` 为主机测试 |
| `upload_sd.py` | 主机端串口 SD 上传工具(CP2102 UART0,触发 `SDUP`,460800 8N1,raw-DEFLATE 4 KiB 块,CRC16 帧 + ACK/NACK;可按 zip 前缀/排除项/断点跳过) |
| `div_rpc.py` + `tests/test_div_rpc.py` | 主机端 Flipper RPC 客户端(原生 USB):自动经 USJ 触发/复位拉起 qFlipper bridge,手写 protobuf 编解码;`ping/info/lock/screen/key/app/ls/cat/reboot` 与库 API;截屏 128×64→PNG、按键注入、存储读写;多块 ESP32-S3 同时枚举时用 `--serial <MAC 子串>` 选板;6 个主机测试 |
| `device_soak.py` | 上机 soak:UART0 日志 + RPC 循环启动/退出全部内置应用、主菜单/锁屏菜单、截屏流与 ping,汇总 heap 水位/错误/失败;2026-12-20 30 min soak 使用本脚本 |
| `device_js_stress.py` | JS Runner 退出回归测试:快速循环打开/关闭文件浏览器(夹杂截屏流)并检查 UART0 无 panic/ViewPort lockup;对应本轮测出的 `js_app_free()` 视图释放顺序竞态修复 |
| `overlay/sdkconfig.defaults.esp32div` | 16 MB Flash、双 OTA 16 MB 分区表、无 PSRAM、UART0 控制台、收紧 WiFi/LWIP |
| `overlay/components/furi_hal/boards/board_esp32div.h` | DIV V2 引脚/能力表(ILI9341/PCF8574/CC1101/SD 20 MHz/IR/NRF24 #1/WS2812)+ 无 PSRAM 约束(`BOARD_ANIMATION_FRAME_RAM_BUDGET 4096`、`BOARD_BT_DEFAULT_DISABLED 1`、`BOARD_HAS_WLAN_APP 1`+`BOARD_WLAN_NO_PSRAM 1`、NRF24 #2/#3 去选通引脚) |
| `overlay/applications/main/nrf24/nrf24_selftest.c` | NRF24 板载 #3↔#2 空口自检:由 `app_start("nrf24","selftest")` 触发,三模块 SPI probe + 20 包双向收发/内容比对,结果写 UART0 `[Nrf24ST]`(正常 GUI 不受影响) |
| `overlay/components/furi_hal/esp_lcd_panel_ili9341.{c,h}` | ILI9341 面板驱动(IDF `esp_lcd` 无内置 ILI9341) |
| `overlay/targets/esp32div/target_input.c` | PCF8574 五键输入(长按 SELECT = Back)+ XPT2046 手势触摸(滑动=方向键、点击=OK、长按=Back;原始轴映射待上机校准) |
| `overlay/components/furi_hal/esp32div_sd_upload.{c,h}` | DIV 专用串口 SD 文件接收任务(补偿无原生 USB OTG);开发/bring-up 工具,任务名 `SdUpload` |
| `patches/0001-esp32div-board.patch` | 显示/SPI/蜂鸣器/构建脚本/(`fam_config.py`(无 PSRAM 板排除 `streaming`;round 2 重新编入 `wlan` 与 `u2f`)/wifi HAL 弱桩/`main/app_main.c` 启动上传任务;M2 加动画帧预算(`animation_storage.c`)、BLE 默认关(`btshim/bt_settings.c`)、bridge/stream 堆日志与截屏流 OOM 防护(`qflipper_bridge.c`、`rpc_gui.c`);后续加 `furi_hal_display.c` 休眠黑帧、`furi_hal_subghz.c`(RMT TX `tx_marker` flash const→DRAM);2026-12-20 加 loader 菜单启动前释放+启动前 OOM 预检/弹窗/堆日志(`components/loader`)、BLE 禁用停栈(`components/btshim/btshim.c`)、无电池视图隐藏(`power.c`/`loader_menu.c`/`interface_settings`/`power_settings`)、RF Spectrum 内部 RAM 条带渲染(`subghz_spectrum.c`)、NRF24 额外两颗 CSN 去选通(`nrf24_hw.c`)、JS Runner 退出顺序修复(`js_app.c`:先 `view_dispatcher_remove_view` 再释放 view,消除 GUI 并发重绘 UAF);2026-12-20 round 2:重新编入 `wlan`/`u2f`(`fam_config.py`)、`wlan` 延迟视图/大数组堆化/表项上限/WiFi 缓冲最小化(`wlan_app.c`/`wlan_hal.c`/各 scene/`sdkconfig.defaults.esp32div`)、`LOADER_MIN_WLAN 40 KiB` 预检(`loader.c`)、NRF24 #3 SPI 句柄与自检(`furi_hal_spi.c`/`furi_hal_spi_types.h`/`nrf24_hw.c`,`nrf24_selftest.c` 在 overlay)、BadUSB `run:<path>` bench 自动开始参数(`bad_usb_app.c`/`bad_usb_scene_work.c`);2026-12-20 round 3:BLE Spam 视图延迟分配/条件释放与 no-PSRAM 跳过 SD UUID 表(`ble_spam_app.{c,h}` + 8 scenes)、BLE Walk/Spam HAL 64 KiB 堆预检与 controller `INITED` deinit 泄漏修复、`btshim.c` 64 KiB 堆预检、`LOADER_MIN_BLE_SPAM 64 KiB`(`loader.c`);round 4:BLE HID GATT 属性表 40/`ble_hid_ext_profile` 参数/BadUSB 延迟视图与 BLE 停栈(`bad_usb_*`、`btshim.c`)、Evil Portal 跳过 DNS cache/RTCRAM 栈/raw-socket HTTP/默认 192.168.4.1(`wlan_evil_portal.c`)、RPC 截屏流低堆 guard(`rpc_gui.c`) |
| `patches/0002-zh-localization.patch` | 简体中文显示层:`components/gui/canvas.c` 在绘制/量宽前查表并临时切 `primary_zh`,命中非 ASCII 时生效;`components/gui/CMakeLists.txt` 加 `zh_i18n.c`/`zh_strings.c`/`zh_font.c` |
| `localization/zh_CN/zh-CN.tsv` | 唯一译文源(英文原文→简体中文);`tools/zh_l10n_gen.py` 生成 `overlay/components/gui/zh_strings.c` 与 `zh_font.c` |
| `tools/zh_l10n_gen.py` / `localization/zh_CN/README.md` | 生成/校验字典与 Fusion Pixel 子集字库;方案、边界、增改流程见 README;规格见 [`../docs/10-zh-localization.md`](../docs/10-zh-localization.md) |

## 用法(需 ESP-IDF v5.4.1 + 硬件)

```bash
./fetch_upstream.sh                        # -> ~/DSH/Dev/flipper32-div @ pin
./build_div.sh ~/DSH/Dev/flipper32-div build_esp32div
# 等价于 apply.sh + idf.py -B <build_dir> -DFLIPPER_BOARD=esp32div ... build
# 产物 build_esp32div/furi_esp32.bin
```

烧录前先备份原片,再全量写(务必先备份并验证可恢复):

```bash
python3 <repo>/firmware-flipper/flash_div.py backup --port /dev/ttyUSB0 \
  --out ~/DSH/Dev/rf-lab/div-backups/div-v2-factory.bin
python3 <repo>/firmware-flipper/flash_div.py flash-full --port /dev/ttyUSB0 \
  --bootloader build_esp32div/bootloader/bootloader.bin \
  --partition-table build_esp32div/partition_table/partition-table.bin \
  --app build_esp32div/furi_esp32.bin \
  --backup ~/DSH/Dev/rf-lab/div-backups/div-v2-factory.bin --dry-run
# 去掉 --dry-run 才写
```

**上机前必须整片备份原片**并验证可回滚(`flash_div.py backup --verify_flash` 已实测;
DIV 分支 R1 的 `firmware-div/scripts/div_backup.py` 是另一条备份流程)。再写全量:
bootloader @0x0、partition-table @0x8000、app @0x10000(先擦 otadata 或写 `ota_data_initial.bin`)。
现有 DIV 8 MB 表 app 槽 0x330000 装不下 Flipper32 镜像,必须换
`partitions_ota_16mb.csv`。NVS 仍在 0x9000。

## 原生 USB RPC 控制(`div_rpc.py`)

DIV V2 的两个 USB-C:CP2102 接 `/dev/ttyUSB0`(UART0 控制台 / `SDUP` 上传);另一个是
ESP32-S3 原生 USB(GPIO19/20),启动为 USB-Serial-JTAG `303a:1001`,端口可能是
`/dev/ttyACM0` 或 `/dev/ttyACM1`(工具按 `/dev/serial/by-id/` 自动解析)。

```bash
# 原生口从 USJ 303a:1001 → (自动复位 + 发 "qflipper\n") → composite 0483:5740
python3 firmware-flipper/div_rpc.py ping
python3 firmware-flipper/div_rpc.py info
python3 firmware-flipper/div_rpc.py screen --out /tmp/div_screen.png   # 128x64 PNG
python3 firmware-flipper/div_rpc.py key OK                             # PRESS/SHORT/RELEASE
python3 firmware-flipper/div_rpc.py key BACK
python3 firmware-flipper/div_rpc.py app subghz                         # 内置应用名
python3 firmware-flipper/div_rpc.py ls /ext
python3 firmware-flipper/div_rpc.py cat /ext/README.md
python3 firmware-flipper/div_rpc.py reboot
```

- 关闭串口 3 s 后设备自动退出 qflipper 模式并恢复 USJ(可用 `esptool` 刷写/再触发)。
- 设备显示空闲(约 30 s 无输入)会停止 USJ 轮询;工具会自动经 USJ 复位后重试。
- 默认 BLE 关以省 ~55.7 KiB heap;需要时在桌面按 UP → 锁屏菜单 “Enable Bluetooth”
  (`bt_start_stack`),或让 BLE 应用 `bt_profile_start` 按需拉起。BLE 开着时不能同时跑
  Sub-GHz 等重应用 + USB RPC。
- 不要同时开两个句柄访问同一串口;`--port auto` 会优先选原生 USB 设备。
- 本机同时接多个 `303a:1001` 板时用 `--serial 80:45:6B:43:C1:E4`(或 `DIV_RPC_SERIAL`)
  只复位/触发目标板的 USJ;composite qFlipper CDC 仍自动识别。
- 空闲休眠(30 s)时面板不进入 DISPOFF/SLPIN,而是清黑 GRAM(背光残余电流由硬件
  R34 决定);休眠期间 GUI commit / direct RGB565 绘制被丢弃,按键唤醒后重绘。

## 当前覆盖 / 未完成(2026-12-19 M2 上机后)

- **Build PASS(2026-12-20 round 4 最终)**:ESP-IDF v5.4.1;`furi_esp32.bin` **3,007,088 B(0x2DE270,48.30% / 0x5F0000 槽)**,
  sha256 `b8f8dff457981bc478f40166079dfd2d9a34e0b9f0102dec46d926826ad209c7`
  (相对 round 3 `86a01555…ced4`,3,007,744 B,增加 BLE HID GATT/广播参数、BadUSB 延迟视图/BLE
  停栈修复、Evil Portal no-PSRAM DNS cache/RTCRAM 栈/raw-socket HTTP、DMA 堆/TCP buffer
  调优、RPC 截屏流低堆 guard、SDUP lazy RX ring;`~/DSH/Dev/rf-lab/div-flipper-artifacts/SHA256SUMS` 已更新)。
- **Build 历史(2026-12-20 round 3)**:ESP-IDF v5.4.1;`furi_esp32.bin` **3,007,744 B(0x2DE500,48.31% / 0x5F0000 槽)**,
  sha256 `86a01555587420ba0ef41d996318f70d7fb60f7191098f82c5aa4235e42bced4`。
- **Build 历史(2026-12-20 round 2)**:ESP-IDF v5.4.1;`furi_esp32.bin` **3,007,904 B(0x2DE5A0,48.31% / 0x5F0000 槽)**,
  sha256 `9296fd235526d963434570f1562b40b3a22c4607eddf8f24fa7cee2925c921eb`
  (相对 P0 终版 `4fb52f2ce6ef401a1ffe4b0fd8219b3e07afe73a0bcbdfadeec121f64fd2f458`,2,610,944 B,
  增加裁剪版 `wlan` 应用、U2F 应用、NRF24 自检、BadUSB `run:` bench 参数、`LOADER_MIN_WLAN`
  预检与 `sdkconfig`/WiFi 缓冲收紧;`~/DSH/Dev/rf-lab/div-flipper-artifacts/SHA256SUMS` 已更新)。
  (此前 2026-12-19:`3e47e475…` SD 20 MHz、`0ba446d6…` RMT TX 修复、`c9d6a1bd…` 休眠黑帧,均 2,611,904 B。)
  静态 RAM 与 M1 相同
  (`.dram0.bss` 67,448 B、`.dram0.data` 27,332 B、`.iram0.text` 96,667 B)。
- **无 PSRAM 内存修复(M2)**:
  - **动画帧预算**:SD 动画 `dolphin/L*` 共 32 套,帧总大小 1,826–49,461 B;全部读入堆会
    把启动堆从 71 KiB 打到 32–66 KiB,导致 LoaderMenu/SubGHz OOM assert。已加
    `BOARD_ANIMATION_FRAME_RAM_BUDGET = 4096`,超预算动画回退内置 `L1_Tv_128x47`;
    同时把帧指针数组 `malloc` 改 `calloc`,避免失败路径释放未初始化指针。
  - **BLE 默认关**:BLE 栈(Bluedroid + serial profile)实测 ~55.7 KiB;`BOARD_BT_DEFAULT_DISABLED 1`
    让首次无 `.bt.settings` 时默认 `enabled=false`,boot 跳过 BLE 初始化。锁屏菜单
    “Enable Bluetooth” 调用 `bt_start_stack` 按需启动并写回 enabled=1(实测 heap
    99,088→43,284);写回 disabled+重启回到 `BT disabled in settings`。
  - **RPC 截屏流 OOM 防护**:分配失败返回 `PB_CommandStatus_ERROR`,不再解引用 NULL。
  - heap 遥测:bridge 启动/会话开闭、截屏流起停均打印 `heap[...]: free=/largest=`。
- **已上机(实测)**:
  - 原片/中间态备份:`div-v2-factory-2026-12-19.bin`(16 MiB,`verify_flash` OK)、
    `div-v2-flipper-m1-2026-12-19.bin`、`div-v2-div56-2026-12-19.bin`(在 `~/DSH/Dev/rf-lab/div-backups/`)。
  - M1:16 MB 双 OTA 重分区/烧录/verify OK;启动到 `All services started`(~3.0 s)无 panic;
    ILI9341/PCF8574/SD 1 MHz 初始化;整棵 `sdcard.zip` 3,825 文件上传完成(1,249.1 s,CRC 校验);
    `/int` 映射 SD `.int`,`/ext` 资产可读。
  - **M2 原生 USB RPC**:`qflipper\n` → `0483:5740` composite;`div_rpc.py` 实测
    ping/device_info(2.3.5/esp32div/radio_alive)、storage list/info/read/write
    (`/ext` 14.8 GiB、README 4,365 B、`.bt.settings` 9 B)、reboot;
    128×64 截屏流(1,024 B/帧,`avg=58 ms max=111 ms / 60–120 frames`)、按键注入;
    桌面 → 应用菜单 → BACK、锁屏菜单(Enable Bluetooth/Enable WiFi/Disable qFlipper)、
    Sub-GHz Read 扫描页(433.92 MHz / AM650)、Infrared/NRF24 菜单启动与退出全部通过;
    日志 0 panic/assert。截图与完整日志见 `../docs/evidence/2026-12-19-flipper-port-m2-usb-rpc.md`。
  - 关端口 3 s 自动 `Composite uninstalled, USB-Serial-JTAG restored`;下次连接自动经 USJ
    复位+触发(显示空闲后 USJ 轮询停止的兜底)。
- **主机测试**:`firmware-flipper/tests` **16 tests OK**(10 flash + 6 RPC 编解码);
  `div_rpc.py` `py_compile` OK;`flash_div.py flash-full --dry-run` 通过。
- **横屏(天线在左)+ 按键旋转(M2 实物需求)**:最终布局为横持设备、天线在左、D-pad 在右,等价 TFT_eSPI rotation 3 = `MV|MX|MY|BGR`(MADCTL `0xE8`),`320×240`、`SWAP_XY/MIRROR_X/MIRROR_Y=true`、`COLOR_ORDER_BGR=true`;UI 等比 312×156 居中(`Display initialized (128x64, scaled 312x156, stripe=8 lines, buf=5120 bytes)`),启动 heap 126,984 B。PCF 物理位保持 stock(bit7=朝天线,bit5=背天线,bit3=原左,bit4=原右,bit6=SELECT),`BOARD_INPUT_DPAD_ROTATE 1` 在 `target_input.c` 里旋转逻辑键:bit7→Left、bit5→Right、bit3→Down、bit4→Up、SELECT→Ok(长按 Back 不变);XPT2046 触摸猜测同步旋转(`SWAP_XY=1, INVERT_Y=1`,待实机校)。中间竖屏版本记录在 [`../docs/evidence/2026-12-19-flipper-display-fix.md`](../docs/evidence/2026-12-19-flipper-display-fix.md),最终版见 [`../docs/evidence/2026-12-19-flipper-landscape-left.md`](../docs/evidence/2026-12-19-flipper-landscape-left.md)。
- **已现场确认(用户,固件 `114f9cef`/`c9d6a1bd`)**:横屏(天线左)屏幕方向/镜像/颜色正确、PCF 按键方向正常、30 s 空闲休眠黑屏与按键恢复。
- **Sub-GHz 与 C3 互测(固件 `0ba446d6`)**:DIV `Sub-GHz → Read` 在 433.92/315.00 解出 C3 Princeton 固定码 `555503`/`155530`/`0F0F0F`(TE 348us, GT 28);DIV RPC TX `.sub` 被 C3 接收为 `RX id=1/21/2/22`,双向双频段通过;首次 DIV→C3 失败因 `tx_marker` 在 flash 被 `CONFIG_RMT_ISR_IRAM_SAFE` 拒绝,已改 DRAM 后通过(见 [`../docs/evidence/2026-12-19-flipper-rf-c3-mutual.md`](../docs/evidence/2026-12-19-flipper-rf-c3-mutual.md))。
- **Sub-GHz 补测(同固件 `0ba446d6`)**:GUI `Saved → Emulate` 回放 433/315 `.sub`→C3
  `RX id=1/21`;Frequency Analyzer 在 C3 `LONG` 时读 433.948 MHz / 314.999–315.019 MHz;
  Read RAW(315)抓取 `SEND 21` 保存 `RAW_oh_no_habar.sub`(12,414 B、2,661 samples、
  12 帧 0x555503)并回放→C3 `RX id=21 315M 5555034B`;C3 `LONG` 连续波形末 bit low
  约 1.37 ms,其 RAW 回放会解成 555502(id=27)。RF Spectrum 在本板无 PSRAM 下报
  "Unable to start RF Spectrum"(fb 153,600 B 只从 `MALLOC_CAP_SPIRAM` 分配,无崩溃)。
- **SD 20 MHz(固件 `3e47e475`)**:`BOARD_SD_SPI_FREQ_KHZ 20000`;卡 SC16G 挂载
  `actual=20000 kHz`;RPC 读 321 KB 文件 56.1→~115 KiB/s(2.08×),16 KB 读/写约 2.3×;
  3/3 硬复位挂载、3 次大文件读 sha 一致、10/10 轮 16 KB 随机写读一致、20 MHz 下
  Sub-GHz 接收回归通过(见 [`../docs/evidence/2026-12-19-flipper-sd-20mhz.md`](../docs/evidence/2026-12-19-flipper-sd-20mhz.md))。
- **2026-12-20 P0 自动项(终版固件 `4fb52f2c…`)**:范围裁剪(无电池假 UI 隐藏、死 wlan
  Update Firmware/Web-Filesystem 隐藏);loader 菜单先释放 ~24 KB 再启动并返回桌面;
  启动前 OOM 预检+`Out of Memory` 弹窗(不阻塞 loader/RPC);BLE 关闭 `bt_handle_stop_stack`
  释放 ~55 KB;21 个内置应用扫测无错误;RF Spectrum 内部 RAM 条带渲染(启动/首扫/BACK 回
  Sub-GHz 菜单);NRF24 #1 去选通 #2/#3 后 probe+Spectrum 柱通过、IR 回归通过;
  Playlist 两项(433+315)被 C3 收到 id=1/21;Jammer 启停;Bruteforce 菜单;首轮 30 min soak
  在 1298 s 暴露 JS Runner 退出视图 UAF 竞态并修复(`js_app_free` 先 `remove_view` 再释放
  console/loading view),80 轮专项压力 + 终版 30 min soak + heap floor 通过;Read RAW 433.92 捕获/保存/
  回放通过(5,052 samples,C3 回放 id=1 433M 5555034B);能力矩阵初稿完成。详见
  [`../docs/evidence/2026-12-20-flipper-p0-scope-memory.md`](../docs/evidence/2026-12-20-flipper-p0-scope-memory.md)、
  [`../docs/evidence/2026-12-20-flipper-p0-soak30.md`](../docs/evidence/2026-12-20-flipper-p0-soak30.md)、
  [`../docs/evidence/2026-12-20-flipper-readraw-433.md`](../docs/evidence/2026-12-20-flipper-readraw-433.md)、
  [`../docs/evidence/2026-12-20-flipper-capability-matrix.md`](../docs/evidence/2026-12-20-flipper-capability-matrix.md)。
- **未验(下一批/人工)**:长按 SELECT=Back 手感、XPT2046 手势/阈值、蜂鸣器/WS2812、
  RF Spectrum 实物彩色画面目视、IR 学习/发射空口、BLE 手机/PC 配对与串口数据交互、
  BLE HID 真机/RPC 活跃配对、BLE Spam Walk/Auto Walk/Tracker/Geiger/Airoha RACE 与手机弹窗、
  Sub-GHz 其它协议族/TPMS/多键/Jammer 实效、`wlan` Smart Deauth/Deauth All/SAE Flood/
  Handshake/ARP/端口扫描/WebFS 传输/OTA 下载/掉线回退、Evil Portal Router verify/Karma/
  Bridge/DHCP option 114/真机 captive portal、
  外部 `.fap`/mJS、BadUSB 向真实桌面注入、U2F REGISTER/AUTHENTICATE/浏览器、
  USB-Storage 主机写入/物理退出、NFC/I²S/iButton/RDM6300(硬件缺口)、GPL/第三方 Notice 全量清理。
  调试留下 `/ext/uptest.bin`(4,096 B)、`/ext/wifi/RF-Lab-1B59.txt`(round 3)与
  `/ext/badusb/ble_rflab.txt`、`/ext/sdup_test.txt`(round 4),均可在文件浏览器删除。
- 详细证据:[`../docs/evidence/2026-12-19-flipper-port-m2-usb-rpc.md`](../docs/evidence/2026-12-19-flipper-port-m2-usb-rpc.md)
  (M1:[`2026-12-19-flipper-port-m1-bringup.md`](../docs/evidence/2026-12-19-flipper-port-m1-bringup.md))。

## 许可

overlay/patch 与 Flipper32 上游一起构成 GPL-3.0 衍生作品;`hw/esp32div` 分支
2026-12-19 已批准在分支内直接复用 GPL-3.0,公开分发前需整分支满足 GPL-3.0 义务
(并解决 `firmware-div` 既有的 RF24 × arduinoFFT 冲突)。`master` C3 主线不引入。

## M1 上机操作单(需要硬件在场)

产物与 SD 资产已放仓库外 `~/DSH/Dev/rf-lab/div-flipper-artifacts/`:
`furi_esp32.bin`(2,611,952 B,sha256 `114f9cef…d778`)、`bootloader.bin`、
`partition-table.bin`、`ota_data_initial.bin`、`sdcard.zip`(v2.3.5)与 `SHA256SUMS`。

1. **确认串口**:`ls -l /dev/ttyUSB*`(DIV 是 CP2102,通常 `/dev/ttyUSB0`);同一时间只开一个句柄。
2. **整片备份原厂 16 MiB(必须先做)**:
   ```bash
   python3 firmware-flipper/flash_div.py backup --port /dev/ttyUSB0 \
     --out ~/DSH/Dev/rf-lab/div-backups/div-v2-factory-$(date +%F).bin
   # 产出 .bin + .sha256;脚本会再跑 verify_flash
   ```
3. **dry-run 全量烧录**(确认闸门与命令):
   ```bash
   python3 firmware-flipper/flash_div.py flash-full --port /dev/ttyUSB0 \
     --bootloader ~/DSH/Dev/rf-lab/div-flipper-artifacts/bootloader.bin \
     --partition-table ~/DSH/Dev/rf-lab/div-flipper-artifacts/partition-table.bin \
     --app ~/DSH/Dev/rf-lab/div-flipper-artifacts/furi_esp32.bin \
     --backup ~/DSH/Dev/rf-lab/div-backups/div-v2-factory-YYYY-MM-DD.bin --dry-run
   ```
4. 去掉 `--dry-run` 真正烧录:写 bootloader `0x0` + 16 MB 双 OTA 分区表 `0x8000` +
   app `0x10000` + ota_data `0xBF0000`,随后 `verify_flash 0x10000`。不擦 NVS(0x9000)。
5. **准备 SD 卡**:FAT32;可把 `sdcard.zip` 解压到卡根目录(不要多套一层 `sdcard/`),
   插卡;或在 DIV 上电且 `SdUpload: listening on UART0` 后用串口上传:
   ```bash
   ~/.espressif/python_env/idf5.5_py3.14_env/bin/python firmware-flipper/upload_sd.py \
     --port /dev/ttyUSB0        # 默认会上传 sdcard.zip 全部文件;--no-reset/--only/--exclude
   ```
   (921600 连续突发会丢字节,协议固定 460800;文件名/路径上限 250 字节,仅允许 `/ext/`。)
6. **串口看启动**(115200),拔插 USB 冷启动;记录完整启动日志与现象:
   - 屏幕是否出现 Flipper Desktop(方向/颜色若不对,改 `board_esp32div.h` 的
     `BOARD_LCD_SWAP_XY/MIRROR_X/MIRROR_Y/INVERT_COLOR` 后重编);
   - PCF 五键方向/OK;长按 SELECT = Back;XPT2046 滑动/点击/长按(方向不对改
     `BOARD_TOUCH_SWAP_XY/INVERT_X/Y`);
   - SD 挂载(现默认 20 MHz)、`/ext` 资产;蜂鸣器/WS2812;Sub-GHz/IR/BLE。
7. **回滚原厂固件**:
   ```bash
   python3 firmware-flipper/flash_div.py restore --port /dev/ttyUSB0 \
     ~/DSH/Dev/rf-lab/div-backups/div-v2-factory-YYYY-MM-DD.bin
   ```
8. 上机结果写新文件 `docs/evidence/YYYY-MM-DD-*.md`(失败也写),不要改旧证据。
