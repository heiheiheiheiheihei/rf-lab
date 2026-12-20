# 2026-12-20 · Flipper 移植 BLE HID / BLE Spam 全场景 / WiFi 攻击(SSID Spam、Deauth、Evil Portal)与 C3 对端互测

关联:[`../09-ref-flipper-port.md`](../09-ref-flipper-port.md) ·
[`2026-12-20-flipper-capability-matrix-r4.md`](2026-12-20-flipper-capability-matrix-r4.md) ·
[`2026-12-20-flipper-ble-c3.md`](2026-12-20-flipper-ble-c3.md)(round 3,旧值不改) ·
[`2026-12-20-flipper-capability-matrix-r3.md`](2026-12-20-flipper-capability-matrix-r3.md)

对端:RF-Lab C3 ESP32-C3(`/dev/ttyACM1`,原厂 RF-Lab `fw=0.7.2 build=68b2bf5`,BLE
`RF-Lab-1B59`,BLE MAC `50:78:7D:62:1B:5A`)。本轮用 C3 临时探针(均在仓库外 `/tmp`,未进仓库)
分别充当:Bumble/ESP-HID 主机(`esp_hid_host`,BLE HID central)、NimBLE BLE 扫描器(WiFi
SSID Spam / Ble Spam 空口捕获)、WiFi AP + promiscuous monitor + STA/HTTP 客户端(Deauth/Evil
Portal 验证)。测试结束已把 C3 整片 4 MiB 备份写回并 `verify_flash` 通过。

本轮测试目标是用户指定的三项:**BLE HID、WiFi 攻击、BLE Spam**。过程中发现并修复了
no-PSRAM 下 3 类真实缺陷:BLE HID GATT 属性表上限/自定义广播参数、BadUSB 退出 Ble 栈泄漏、
Evil Portal 在 DMA-capable 内部堆耗尽时 DHCP/TCP 静默失败。

## Build

- 沙箱 `/tmp/fzres/f32/f32`(上游 pin `e420310605410aa951ab03d65a410cc7aedb7277`,ESP-IDF v5.4.1,
  `FLIPPER_BOARD=esp32div`,`idf.py -B build_div_541 -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.esp32div" build`)。
- 终版 `furi_esp32.bin`:**3,007,088 B(`0x2DE270`,48.30% of `0x5F0000` 槽;剩余 3,218,832 B)**,
  sha256 **`b8f8dff457981bc478f40166079dfd2d9a34e0b9f0102dec46d926826ad209c7`**
  (上一版 round 3 `86a01555…ced4` 为 3,007,744 B)。
- 产物已同步到仓库外 `~/DSH/Dev/rf-lab/div-flipper-artifacts/furi_esp32.bin` 与 `SHA256SUMS`。
- 补丁 `firmware-flipper/patches/0001-esp32div-board.patch`:**89 个 tracked 文件改动,
  5,597 行 / 240,193 B**, sha256 `a7c3217474d380e279c7132cf6caf18bfdf2d3c96841dab0e118b87d8fee4ac8`;
  在 `/tmp/fz_verify_r4`(干净 pin clone)重跑 `apply.sh` 后 tracked diff 与沙箱一致,
  8 个 overlay 新文件 / `targets/esp32div` 逐文件一致。
- 主机测试:`python3 -m unittest discover -s firmware-flipper/tests` **16 tests OK**;
  `py_compile`(`div_rpc.py/upload_sd.py/flash_div.py/device_soak.py/device_js_stress.py`)OK。
- 改动汇总(overlay 2 个 + patch):
  - `overlay/sdkconfig.defaults.esp32div`:
    - `CONFIG_BT_GATT_MAX_SR_ATTRIBUTES=40`(原 20):BadUSB BLE HID 的 GATT 表约 27 个属性,
      20 时 `esp_ble_gatts_create_attr_tab` 返回 `ESP_ERR_INVALID_ARG` 且 esp_hid 忽略,
      导致 `hidd_started` 永远为 0、不广播;
    - `CONFIG_LWIP_MAX_SOCKETS=8`(round 4 试过 16/10,最终保持 8;Evil Portal 自建 raw
      HTTP server 只用 1 listen + 1 client + 1 DNS socket);
    - `CONFIG_HTTPD_MAX_REQ_HDR_LEN=1024` / `CONFIG_HTTPD_MAX_URI_LEN=512`;
    - `CONFIG_LWIP_TCP_SND_BUF_DEFAULT=2880` / `CONFIG_LWIP_TCP_WND_DEFAULT=2880`;
    - `# CONFIG_LWIP_TCP_QUEUE_OOSEQ is not set`;
    - `CONFIG_LWIP_TCP_OVERSIZE_QUARTER_MSS=y`(359 B;`LWIP_NETIF_TX_SINGLE_PBUF=1` 要求
      TCP_OVERSIZE 打开,默认 MSS=1436 的 oversize pbuf 会耗尽小堆)。
  - `overlay/components/furi_hal/esp32div_sd_upload.c`:UART RX ring 改为按需
    `UPLOAD_IDLE_RX_RING=1024` / `UPLOAD_SESSION_RX_RING=8192`,空闲多释放 ~7 KiB 内部 RAM;
    上传会话开始/结束重装 UART0 driver。SDUP 回归通过(见 Device §6)。
  - `applications/main/bad_usb/bad_usb_app.{c,h}` + scenes:`bad_usb_ensure_view()` 进入场景时
    延迟分配 View,释放时只释放已分配视图(no-PSRAM 下 BLE HID 启动前省 ~5 KiB)。
  - `applications/main/bad_usb/helpers/ble_hid_ext_profile.c`:`ble_profile_hid_ext_start()`
    不再忽略 `profile_params`,正确应用自定义 BLE MAC / 广播名(`DIV-HID*`)。
  - `components/btshim/btshim.c`:`bt_profile_restore_default()` 在 `bt_settings.enabled=false`
    时停栈并释放 radio(修 BadUSB 退出 BLE 栈 ~56 KiB 残留);`bt_handle_start_stack()` 在
    `profile_claim` 时不再先拉起串口 profile 广播。
  - `components/rpc/rpc_gui.c`:截屏流启动前检查内部 RAM(要求 `free≥12 KiB && largest≥6 KiB`),
    不足返回 `PB_CommandStatus_ERROR`,避免低堆下 `GuiRpcWorker` 线程分配失败 assert。
  - `applications/main/wlan_app/wlan_evil_portal.c`(本轮主要工作):
    - no-PSRAM 跳过 20 KiB DNS forward cache(原注释说放 PSRAM,实际 `malloc` 吃内部堆,
      `esp_wifi_init` 直接 `ESP_ERR_NO_MEM`);所有 cache helper 已 NULL-safe;DNS 栈局部
      `cached[512]` 改为复用 `buf`(省 512 B 栈),no-PSRAM DNS 栈 3072 B;
    - **核心根因**:no-PSRAM 下 `MALLOC_CAP_INTERNAL` 可用堆里有一块 **RTCRAM(非 DMA-capable)**
      不能被 WiFi 动态 TX 拷贝使用;HTTPD/DNS 任务栈和 `httpd_data` 默认从 DMA-capable 堆分配,
      导致 AP 模式下 DMA 最大块只剩 ~0.3–1.4 KiB,`esp_wifi_internal_tx` 返回 `ESP_ERR_NO_MEM`
      (`dhcps send_offer udp_sendto result -1` / `httpd send` 超时),表现为 **DHCP 不回应、
      portal HTML body 发不出去**。修复:把 DNS 与 HTTP 任务栈放进 RTC fast RAM
      (`MALLOC_CAP_RTCRAM`,CPU 可访问、不占 DMA heap),并把 Evil Portal 的 HTTP 层从
      `esp_http_server` 换成本文件内的 raw-socket 最小服务器:一次响应只发「头 + Content-Length
      体」,无 chunk framing / 数十次小 send / `httpd_data`/3 个内部 socket,启动后
      `heap_free=12,300 / dma_free=10,952`(原 httpd 版 `heap_free≈10,052 / dma_free≈9,216`
      且后续请求仍持续掉血);
    - Evil Portal AP 使用默认 `WIFI_AP_DEF` 配置 **192.168.4.1/24 + DHCP 192.168.4.2–254**;
      DNS hijack 返回 192.168.4.1;Apple CNA meta-refresh 同步为 192.168.4.1;
      (注:未设置 DHCP option 114,依赖 HTTP 探针 302/200 触发 CNA;与上游 Bruce 默认
      172.0.0.1 不同。)
    - DHCP server 由 AP_START 默认 handler 自动启动,代码只记录状态;DNS task 先于 HTTP
      task 启动并优先 RTCRAM→内部 RAM 回退;WiFi `dynamic_tx_buf_num=4`。
  - 未改旧证据文件;所有新数值写在本文件与 r4 能力矩阵。

## Device

DIV 终版固件 `b8f8dff4…` 烧录到 `ota_0`(0x10000,`esptool write_flash`,NVS 未动);
主机同时接 DIV CP2102 UART0(`/dev/ttyUSB0`)、DIV 原生 USB RPC(`80:45:6B:43:C1:E4`)、
C3 USB-Serial-JTAG(`/dev/ttyACM1`)。

### 1. BLE HID(BadUSB BLE 模式 → C3 ESP-HID 主机)

- C3 临时探针:`/tmp/c3_hid_host`(ESP-IDF Bluedroid `esp_hid_host` demo 改造:4 s 扫描、
  过滤 `BadUSB/DIV-HID/Control/Spark`,打印 `OPEN_TARGET/OPEN_CALL/HIDIN/SESSION_END`,
  GATTC OPEN 时 `esp_ble_set_encryption(MITM)`)。
- DIV 侧 SD 脚本 `/ext/badusb/ble_rflab.txt`:
  `BLE_ID 50:78:7D:62:1B:5C DIV-HID3` / `DELAY 8000` / `STRING rflab` / `ENTER`;
  通过 RPC `app_start("bad_usb","run:/ext/badusb/ble_rflab.txt")`,启动 0.4 s 后关闭 RPC
  (关闭 qFlipper bridge 后 `heap[bridge-stopped]: free=35696 largest=10240`)。
- DIV 日志:启动 BLE 栈(`BtSrv: Starting BLE stack...`,堆余 35.7 KiB)→
  `ble_hid: alloc name=DIV-HID3 mac=50:78:7d:62:1b:5c bonding=1 pairing=0` →
  `adv_config name_len=8 adv_name_len=8 uuid=0x1812 name_type=0x09 raw_len=17` →
  `ADV_START_COMPLETE status=0` → `hidd event: CONNECT` → `gap event: NC_REQ` →
  `BLE authentication complete`。
- C3 日志:`OPEN_TARGET d0:78:7d:62:1b:5c name=DIV-HID3` → `GATTC OPEN status=0` →
  `BLE GAP NC_REQ passkey:238649`(双方 LE SC Numeric Comparison 自动确认)→
  `SMP_COMPLT_EVT reason=0x0 sec_level=0x4` → `BLE GAP AUTH SUCCESS` →
  `OPEN_CALL` → `d0:78:7d:62:1b:5c OPEN: DIV-HID3` →
  **15 条 `HIDIN` 报告**:键盘 `r/f/l/a/b/Enter`(usage `0x15/0x09/0x0f/0x04/0x05/0x28`,
  每键后跟全 0 释放报告,共 12 条 Keyboard id=1)+ Consumer Control id=3 零报告 +
  Mouse id=2 零报告;`SESSION_END inputs=15 open=1 closed=0`。
- 证据:[`2026-12-20-flipper-ble-hid.log`](2026-12-20-flipper-ble-hid.log)、
  [`2026-12-20-flipper-ble-hid-c3.log`](2026-12-20-flipper-ble-hid-c3.log)、
  [`2026-12-20-flipper-ble-hid-run.txt`](2026-12-20-flipper-ble-hid-run.txt)。
- **已知限制(必须写清)**:BLE HID 的配对/加密只在 **qFlipper RPC/bridge 关闭后**(堆足够,
  实测 bridge 停止后 free=35,696 B)成功;RPC 活跃(串口+截屏流占堆,free 仅 ~4–6 KiB)时
  SMP 在 public key exchange 阶段超时 `ESP_AUTH_SMP_CONN_TOUT (0x66)`,配对失败。即:
  独立在设备上运行 BadUSB BLE(或先关 qFlipper/退出 RPC)可用;不能声称 RPC 活跃时可用。
  另:仅用 C3 ESP-HID 主机验证,未用手机/Windows 蓝牙栈验证;BLE 连接建立后未重新测试
  RPC 截屏流(此时堆仅剩 ~几 KiB,截屏流 guard 会拒绝)。

### 2. BLE Spam(Spam 菜单 10 种攻击 → C3 NimBLE 扫描器空口捕获)

- C3 临时探针:`/tmp/c3_ble_scan`(NimBLE 主动扫描,输出 `DEV <addr> type rssi name adv`)。
- DIV 通过 RPC 依次进入 `BLE Spam → Spam` 的 10 个攻击(索引 0–9),每项运行约 7.5 s,
  截屏保存。DIV 日志每项 `Spam thread started (attack=N)`、3 个 `Cycle: ok=1` 样本、
  `Spam thread stopped, 74–81 packets`、`BLE spam HAL stopped (free=78980)`;
  全过程 `BLE spam HAL heap: free=78980 largest=22528`(首项 `free=79112 largest=31744`),
  10 项结束后 `Application stopped. Free heap: 90036, min=14672`,无 OOM/panic。
- DIV 屏幕样本:
  - attack 0 Apple Device Popup:`AirPods Pro` / `AirPods Pro 2nd Gen` / `AirPods Pro 2nd Gen USB-C`,80 packets;
  - attack 1 Apple Action Modal:`AppleTV AutoFill` / `AppleTV Connecting...` / `Join This AppleTV?`,78 packets;
  - attack 2 Apple NotYourDevice:AirPods 系列,81 packets;
  - attack 3 Google FastPair:`FastPair`,78 packets;
  - attack 4 MS SwiftPair:`Windows Protocol` / `DLL Missing` / `Download Windows 12`,79 packets;
  - attack 5 Samsung Buds:`Fallback Buds` / `Fallback Dots` / `Light Purple Buds2`,78 packets;
  - attack 6 Samsung Watch:`Fallback Watch` / `White Watch4 Classic 44m` / `Black Watch4 Classic 40m`,78 packets;
  - attack 7 Xiaomi QuickConnect:`Xiaomi Device`,79 packets;
  - attack 8 Pair Spam:`Your Sister's Apple Watch` / `Mom's iPad` / `Dad's Headphones`,74 packets;
  - attack 9 Pair Spam Rickroll:`Never Gonna Give You Up` / `Rick Astley Bluetooth` / `Never Gonna Let You Down`,81 packets。
- C3 扫描器 10 个窗口聚合分类(脚本按 ADV 签名/名称统计):
  `apple_device=74`, `apple_action=75`, `fastpair=76`, `swiftpair=75`, `samsung_buds=73`,
  `samsung_watch=76`, `xiaomi=76`, `pair_spam_name=346`, `other=157`(含 Apple
  NotYourDevice/空名/截断帧)。样例 ADV:
  - Apple Action:`0AFF4C000F05C027D8C610`
  - FastPair:`03032CFE06162CFE72EF8D020A08`
  - SwiftPair:`16FF060003008057696E646F77732050726F746F636F6C`
  - Samsung Buds:`1BFF750042098102141503210109EE7A010C063C948E00000000C70010FF75`
  - Samsung Watch / Xiaomi 等见日志;Pair Spam 名称在 DIV 日志中逐周期变化。
- 证据:[`2026-12-20-flipper-ble-spam.log`](2026-12-20-flipper-ble-spam.log)、
  [`2026-12-20-flipper-ble-spam-c3-r4.log`](2026-12-20-flipper-ble-spam-c3-r4.log)、
  [`2026-12-20-flipper-ble-spam-run.txt`](2026-12-20-flipper-ble-spam-run.txt)、
  10 张截图 `2026-12-20-flipper-ble-spam-{apple_popup,apple_action,apple_notyour,fastpair,swiftpair,samsung_buds,samsung_watch,xiaomi,pair_spam,pair_rickroll}.png`。
- 未验:Walk / Auto Walk / Tracker(Geiger)/ Airoha RACE 场景未跑;仅验证广播空口发射,
  未验证手机/Windows 端实际弹窗与配对流程。

### 3. WiFi Evil Portal(默认 192.168.4.1 AP + DHCP + DNS hijack + HTTP 捕获)

- 流程:RPC `app_start("wlan")` → 主菜单 9 个 DOWN 选 `Evil Portal` → 设置菜单 7 个 DOWN 选
  `Start`;C3 作为 STA 连接开放 AP `Free WiFi`(channel 6),经 DHCP 获取 `192.168.4.2/24`
  (gw/dns 192.168.4.1);依次请求:
  1. `GET http://example.com/` → DNS hijack 返回 A=192.168.4.1,HTTP 200
     `Content-Length: 3733`,C3 收到 **3,843 B 完整响应**(Google Sign in 页面);
  2. `POST http://example.com/post` body `email=lab%40test.local&password=rflab1234&step=2`
     → DIV `Captured: lab@test.local / ***`(密码日志脱敏),C3 收到 **3,814 B**
     (200,`Content-Length: 3704`);
  3. `GET http://example.com/generate_204` → 302 `Location: http://accounts.googl.com/`,
     C3 收到 123 B 完整响应。
- DIV 日志关键行:
  - `AP_START`;`DHCPS status=1 (get=ESP_OK)`;`AP IP=192.168.4.1`;
  - `httpd_start OK, raw fd=56 heap_free=12300 largest=10752 dma_free=10952 dma_largest=10752`;
  - `AP_STACONNECTED 50:78:7d:62:1b:58 aid=1 heap=10448 largest=9216 dma_free=9352 dma_largest=9216`;
  - `AP_STAIPASSIGNED 192.168.4.2`;
  - `DNS q='example.com' type=1 -> A`(3 次);
  - `TCP open fd=58 from ?:0 heap_free=10424 largest=8704`(getpeername IPv4 格式日志为 `?`,
    仅日志瑕疵,不影响连接)→ `GET /` → `TCP close`;
  - `POST /post content_len=48` → `Captured: lab@test.local / ***` → `TCP close`;
  - `probe-redirect /generate_204 -> http://accounts.googl.com/` → `TCP close`;
  - 停服:`stopping DNS task` / `stopping HTTP server` / `esp_wifi_stop + deinit` /
    `AP_STADISCONNECTED ... reason=2` / `AP_STOP` / `Evil Portal STOPPED`;
  - `Application stopped. Free heap: 72568, min=2192`,无 panic/OOM/栈溢出。
- 说明:
  - 测试期间 RPC `capture` 请求被 `rpc_gui.c` 低堆 guard 拒绝(`Not enough heap for screen
    stream: free=...<12 KiB` / `start_stream failed status=1`),因此没有“运行中”截图;
    只有启动前菜单/设置截图与退出后桌面截图。UI 本身在设备屏幕正常显示(日志 `Evil Portal
    ACTIVE`/捕获计数由 view 更新)。
  - 调试过程(未单独落盘)曾实测:`udp_sendto result -1`、`WLANIF_TX ret=0x101`(ESP_ERR_NO_MEM)、
    `httpd_sock_err error in send : 11`;根因是 DMA-capable 堆耗尽,修复为上述 RTCRAM 栈 +
    raw HTTP server。修复后 DHCP 与 3.7 KiB HTML 全量收发通过。
- 证据:[`2026-12-20-flipper-evil-portal.log`](2026-12-20-flipper-evil-portal.log)、
  [`2026-12-20-flipper-evil-portal-c3.log`](2026-12-20-flipper-evil-portal-c3.log)、
  [`2026-12-20-flipper-evil-portal-run.txt`](2026-12-20-flipper-evil-portal-run.txt)、
  [`2026-12-20-flipper-evil-portal-menu.png`](2026-12-20-flipper-evil-portal-menu.png)、
  [`2026-12-20-flipper-evil-portal-settings.png`](2026-12-20-flipper-evil-portal-settings.png)、
  [`2026-12-20-flipper-evil-portal-after.png`](2026-12-20-flipper-evil-portal-after.png)。
- 未验:Router 模板 verify-creds 路径、Karma、Bridge/NAPT 上游转发、DHCP option 114 CNA
  弹窗(未设置 option 114)、手机/Windows/macOS 真机 captive portal 弹窗;仅 C3 客户端
  按 HTTP 级别验证。

### 4. WiFi SSID Spam(Funny SSIDs)

- RPC `app_start("wlan")` → 主菜单 4 个 DOWN 选 `SSID Spam` → 菜单进入 `Funny SSIDs`
  (截图 `Frames: 1101, Mode: Funny, Spamming...`)。C3 monitor 在 11 个信道 hop,
  约 30 s 捕获 **149 个不同假 SSID** / 402 条 beacon(对比真实周边 AP 数个),看到
  `VIRUS.EXE`、`404 Wi-Fi Unavailable`、`Pretty Fly for a Wi-Fi`、`LAN Solo`、
  `The LAN Before Time`、`Silence of the LANs`、`House LANister`、`Winternet Is Coming`、
  `Bill Wi the Science Fi`、`I Believe Wi Can Fi`、`Tell My Wi-Fi Love Her`、
  `No More Mister Wi-Fi`、`FBI Surveillance Van 4`、`Loading...` 等;随机 BSSID 每次不同,
  跨信道 1/3/4/5/7/9/10/11。
- DIV 日志无 panic/OOM;`WlanHal: WiFi stopped`;退出 free=72,632, min=9,736。
- 证据:[`2026-12-20-flipper-ssid-spam.log`](2026-12-20-flipper-ssid-spam.log)、
  [`2026-12-20-flipper-ssid-spam-c3.log`](2026-12-20-flipper-ssid-spam-c3.log)、
  [`2026-12-20-flipper-ssid-spam-run.txt`](2026-12-20-flipper-ssid-spam-run.txt)、
  `2026-12-20-flipper-ssid-{main,after4down,menu,run-early,run-late}.png`。

### 5. WiFi 定向 Deauth(目标 C3 AP `DIV-TEST-AP` ch1)

- C3 临时探针启动 SoftAP `DIV-TEST-AP`(BSSID `50:78:7D:62:1B:59`,ch1)并同信道
  promiscuous monitor;DIV `wlan` → `Select Wifi` 扫描 → 选中 `DIV-TEST-AP` →
  `Deauth` 场景(**长按 OK:PRESS 保持约 6 s 后 RELEASE**;场景实现为 Press 启动、
  Release 停止)。
- DIV:`WlanDeauth: worker started (channel_mode=0 unicast=0)` →
  约 5 s 后 `WlanDeauth: worker stopped, frames=1942`(约 390 帧/s);
  `Application stopped. Free heap: 72804, min=10180`,无 panic。
- C3 monitor 增量:`deauth=963`、`disassoc=961`(前 40 条事件明细 `MON_EVT`:
  `DEAUTH/DISASSOC ch=1 len=26 rssi=-52/-53 reason=0x01/0x04/0x06/0x07/0x08/0x0a/0x0d/0x0f/0x12/0x28`,
  `ra=ff:ff:ff:ff:ff:ff ta=50:78:7d:62:1b:59 bssid=50:78:7d:62:1b:59`)。
- 证据:[`2026-12-20-flipper-deauth-hold.log`](2026-12-20-flipper-deauth-hold.log)、
  [`2026-12-20-flipper-deauth-hold-c3.log`](2026-12-20-flipper-deauth-hold-c3.log)、
  [`2026-12-20-flipper-deauth-hold-run.txt`](2026-12-20-flipper-deauth-hold-run.txt)、
  `2026-12-20-flipper-deauth-{0-scan,1-selected,2-scene,3-running,4-stopped}.png`。
- 未验:Smart Deauth、Deauth All(会波及其它真实 AP,未在共享环境做)、SAE Flood(WPA3)、
  Handshake Capture、ARP/端口/网络扫描实际结果、WebFS 传输、OTA 下载、STA 掉线回退。

### 6. SDUP 串口上传回归(lazy RX ring)

- 终版固件启动后 `upload_sd.py --port /dev/ttyUSB0 --zip /tmp/sdup_test.zip --no-reset
  --force --no-query` 上传 1 个小文件(44 B)到 `/ext/sdup_test.txt`:
  `done: sent=1 skipped=0 in 0.2s`;随后 RPC `cat /ext/sdup_test.txt` 读回
  `rf-lab sdup lazy-ring regression 2026-12-20\n`,CRC/大小校验通过。
- 证据:[`2026-12-20-flipper-sdup.log`](2026-12-20-flipper-sdup.log)。

### 7. C3 备份/恢复与收尾

- 测试前整片备份:`/tmp/c3-before-ble-scan-2026-12-20.bin`,4,194,304 B,
  sha256 **`f29b6d667fb275fb744a2004391e9ddad60ca2ee9c2fb5d90a83c13004d45455`**。
- 恢复:`esptool --chip esp32c3 -p /dev/ttyACM1 -b 460800 write_flash 0x0 <backup>`
  写 4,194,304 B(29.3 s,`Hash of data verified`);`verify_flash 0x0` 全 4 MiB
  `-- verify OK (digest matched)`;再 `esptool chip_id` 复位进入 RF-Lab。
- 恢复后 C3 串口状态(PIN 行已脱敏):
  - `# RF-Lab fw=0.7.2 (ESP32-C3 + YS-RF34DL)` / `build=68b2bf5 ui=d0824ba5`;
  - `# net mode=sta ap_on=0 has_creds=1 ap=RF-Lab-1B59 ap_ip=192.168.4.1 clients=0 sta=Mark sta_ip=192.168.5.159 rssi=-32`;
  - `# ble on=on adv=yes conn=no name=RF-Lab-1B59 pin=<redacted>`;
  - `# codebook ver=2 count=29/64 migrated=no`;未执行 `WIFI CLEAR`,保存 WiFi 凭据/码库保留。
- 证据:[`2026-12-20-flipper-c3-restore-r4.log`](2026-12-20-flipper-c3-restore-r4.log)、
  [`2026-12-20-flipper-c3-verify-r4.log`](2026-12-20-flipper-c3-verify-r4.log)、
  [`2026-12-20-flipper-c3-status-r4.log`](2026-12-20-flipper-c3-status-r4.log)。
- DIV 终版固件 `b8f8dff4…` 运行中;RPC 会话已断开;测试写入的
  `/ext/badusb/ble_rflab.txt`、`/ext/sdup_test.txt` 仍在 SD 上。

## Unverified

- 手机/Windows/macOS 真机验证:Ble Spam 实际弹窗、BLE HID 与手机/PC 配对、Evil Portal
  手机 captive portal CNA 弹窗(C3 只做协议对端;BLE HID 仅 C3 ESP-HID 主机)。
- Ble Spam 的 Walk / Auto Walk / Tracker(Geiger)/ Airoha RACE 场景。
- WiFi 其它攻击:Smart Deauth、Deauth All、SAE Flood(WPA3)、Handshake Capture、ARP/端口/
  网络扫描结果;Evil Portal 的 Router verify、Karma、Bridge/NAPT;WebFS 传输、OTA 下载、
  STA 运行中掉线回退。
- BLE HID 在 qFlipper RPC/bridge 活跃时配对失败(堆不足);BLE 连接期间 RPC 截屏流未验。
- 物理项(未在本轮重测):XPT2046 触摸/手势、长按 SELECT=Back 手感、蜂鸣器/WS2812、
  IR 空口、Sub-GHz 其它协议族/TPMS/多键/Jammer 实效、BadUSB 真实桌面注入、U2F
  REGISTER/AUTHENTICATE、USB-Storage 写入/物理退出。
- 本轮未重跑 30 min soak(只做上述定向测试;上一轮记录保留)。
