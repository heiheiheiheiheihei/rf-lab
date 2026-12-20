# 2026-12-20 · Flipper 移植 BLE/WiFi 与 C3 对端互测(含 no-PSRAM BLE 崩溃/泄漏修复)

关联:[`../09-ref-flipper-port.md`](../09-ref-flipper-port.md) ·
[`2026-12-20-flipper-capability-matrix-r3.md`](2026-12-20-flipper-capability-matrix-r3.md) ·
[`2026-12-20-flipper-capability-matrix-r2.md`](2026-12-20-flipper-capability-matrix-r2.md)(旧值不改) ·
[`2026-12-20-flipper-wlan-nopsram.md`](2026-12-20-flipper-wlan-nopsram.md)

对端:RF-Lab C3 ESP32-C3 + YS-RF34DL(`/dev/ttyACM1`,原厂 RF-Lab `fw=0.7.2 build=68b2bf5`)。
本轮先用 C3 做 BLE 对端(外设/扫描器)与 AP 对端,测 DIV Flipper 固件的 BLE Walk、
BLE Spam、Flipper BLE 串口广播与 `wlan` STA 连接;测试后 C3 已整片备份并恢复为 RF-Lab 0.7.2。
过程中发现并修复 DIV no-PSRAM 下两个真实的 BLE 内存缺陷:BLE 栈启动 OOM 崩溃、
BLE 停止后 Bluedroid controller 约 30 KiB 泄漏。

## Build

- 沙箱 `/tmp/fzres/f32/f32`(上游 pin `e420310605410aa951ab03d65a410cc7aedb7277`,ESP-IDF v5.4.1,
  `FLIPPER_BOARD=esp32div`,`idf.py -B build_div_541 -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.esp32div" build`)。
- 终版 `furi_esp32.bin`:**3,007,744 B(`0x2DE500`,48.31% of `0x5F0000` 槽;分区检查 `0x311B00 bytes (52%) free`)**,
  sha256 **`86a01555587420ba0ef41d996318f70d7fb60f7191098f82c5aa4235e42bced4`**
  (前一版 round 2 `9296fd23…21eb` 为 3,007,904 B;本轮 BLE 修复后小 160 B)。
- 产物已同步到仓库外 `~/DSH/Dev/rf-lab/div-flipper-artifacts/furi_esp32.bin` 与 `SHA256SUMS`。
- Patch `firmware-flipper/patches/0001-esp32div-board.patch`(**80 files / 178,829 B**,
  sha256 `4925a2b1c9f3223fd2d29949e7804ab34f8528b4aec461c117f1ce6c2f4d213d`);
  在 `/tmp/fz_verify` 重跑 `apply.sh` 后 tracked diff 与沙箱完全一致,8 个 overlay 新文件一致。
- 本轮改动(全部在既有 tracked 文件,无新增 overlay):
  - `applications/main/ble_spam/ble_spam_app.{c,h}` + 8 个 scene:BLE Spam 视图由启动时全部分配
    改为 `ble_spam_ensure_view()` 按场景延迟分配/条件释放;no-PSRAM(`BOARD_WLAN_NO_PSRAM`)跳过
    SD UUID 表加载(`ble_uuid_db_init()`,原占 ~16.4 KiB)。
  - `applications/main/ble_spam/ble_walk_hal.c` / `ble_spam_hal.c`:启动 BLE 栈前检查内部 RAM
    ≥64 KiB(不足记录 `BLE ... HAL heap: free=... largest=...` 并报错退出,不进入 Bluedroid);
    停止时若 controller 状态为 `INITED` 则 `esp_bt_controller_deinit()`;
    记录启动前 `s_bt_was_enabled`,只在原先启用时 `bt_start_stack()` 恢复串口栈。
  - `components/btshim/btshim.c`:`bt_change_profile()` / `bt_handle_start_stack()` 增加 64 KiB
    可用堆预检(不足返回失败 / 置 `BtStatusUnavailable`);`bt_handle_stop_stack()` 原有
    `INITED` deinit 保留并补注释(泄漏点在 `ble_spam_hal.c`/`ble_walk_hal.c` 的旧 `IDLE` 条件)。
  - `components/loader/loader.c`:`LOADER_MIN_BLE_SPAM` 由 42 KiB 提高到 **64 KiB**,
    loader 启动前即弹出明确 `Out of Memory` 预检提示,不静默 OOM。

## Host

- `python3 -m unittest discover -s firmware-flipper/tests -v`:**16 tests OK**(10 flash + 6 RPC)。
- `python3 -m py_compile firmware-flipper/div_rpc.py firmware-flipper/flash_div.py
  firmware-flipper/upload_sd.py firmware-flipper/device_soak.py`:OK。
- `apply.sh` clean apply(见 Build);无 C3 临时探针代码进入仓库。

## Device

测试环境:DIV ESP32-S3 + SD(SC16G),主机同时连接 DIV CP2102 UART0(`/dev/ttyUSB0`)与原生 USB
RPC(`80:45:6B:43:C1:E4`)、C3 USB-Serial-JTAG(`/dev/ttyACM1`)。终版固件 `86a01555…` 已烧录到
DIV `ota_0`(0x10000,`esptool write_flash`)并上机;中间版本 `45661096…7460` 用于定位泄漏,
除 controller deinit/BLE 生命周期修复外与终版相同。

### 1. 修复前故障与修复验证

1. **BLE 栈启动 OOM 崩溃(round 2 固件 `9296fd23…`)**:
   - 现象:RPC 会话下进入 `Bluetooth` → `Walk`(或 Spam 运行),`BleWalkHal: Starting BLE Walk HAL...`
     后串口出现 `BT_OSI calloc failed (caller=... size=16)` 反复,随后
     `assert failed: list_begin list.c:262 (list != NULL)` 重启;下次启动日志显示
     `Found core dump 49860 bytes in flash @ 0xbf2000`。
   - 根因:app 启动时一次性分配 9 个 view 并加载 SD UUID 表(~16.4 KiB),RPC 活跃时剩余堆
     仅 ~47.5 KiB;Bluedroid 实际需要 ~51.8 KiB(RPC + app 下启动前 heap ~33.5 KiB)。
   - 修复:延迟视图 + no-PSRAM 跳过 SD UUID 表 + 64 KiB 预检。修复后 BLE Walk 启动前
     `free=68316 largest=21504` / Spam `free=71820 largest=31744`,正常进入扫描/发射。
2. **BLE 停止后 controller 内存泄漏(中间固件 `45661096…`)**:
   - 现象:BLE Walk 停止后 `BLE Walk HAL stopped` 时 free 仅 38,388 B;随后触发新预检
     `E BtSrv: not enough memory to start BLE stack: free=38388 < 65536`;退出应用后
     `Application stopped. Free heap: 53120`(正常应 ~82–83 KiB),每轮约泄漏 30 KiB。
     证据:[`2026-12-20-flipper-ble-c3-walk-leak.log`](2026-12-20-flipper-ble-c3-walk-leak.log)、
     [`2026-12-20-flipper-ble-c3-scan-leak.log`](2026-12-20-flipper-ble-c3-scan-leak.log)。
   - 根因:`esp_bt_controller_disable()` 后 controller 状态是 `INITED` 而非 `IDLE`;两个 BLE
     HAL 的旧代码只在 `status == IDLE` 时调用 `esp_bt_controller_deinit()`,导致 deinit 从不执行。
   - 修复:状态为 `INITED` 时 deinit;仅当原先 BLE enabled 时才恢复串口 profile 栈。
   - 修复后终版数据:
     - Walk 停止:`free=68316` → `free=68180`;退出应用 `Application stopped. Free heap: 82860, min=4268`;
     - Spam 停止:`free=71820` → `free=71820`;退出应用 `Application stopped. Free heap: 82876, min=6356`;
     - 证据:[`2026-12-20-flipper-ble-c3-connect.log`](2026-12-20-flipper-ble-c3-connect.log)、
       [`2026-12-20-flipper-ble-spam-c3.log`](2026-12-20-flipper-ble-spam-c3.log)。
3. **同一启动内重复生命周期(终版 `86a01555…`,2 轮 × [Spam 4 s + Walk 5 s + 退出])**:
   - 第 1 轮:Spam `free=71932` → stop `free=71932`(40 packets);Walk `free=68028` → stop
     `free=68028`;`Application stopped. Free heap: 82988, min=12216`。
   - 第 2 轮:Spam `free=71940` → stop `free=71940`(40 packets);Walk `free=68048` → stop
     `free=68048`;`Application stopped. Free heap: 82988, min=12188`。
   - 两轮退出后 free 完全一致(82,988 B),无 `not enough memory`、无 panic/assert。
     证据:[`2026-12-20-flipper-ble-lifecycle.log`](2026-12-20-flipper-ble-lifecycle.log)。
4. **loader 预检行为**:此前 WiFi 连接后全局 WiFi 自动启用时(重启后 free ~42,932 B),
   `app_start("ble_spam")` 被 loader 明确拒绝并显示
   `Out of Memory: free=42932 required=65536 app=ble_spam`(不崩溃);关闭全局 WiFi 后恢复。

### 2. DIV BLE Walk(central) ↔ C3 RF-Lab BLE(peripheral)

- C3 侧(测试前):RF-Lab `fw=0.7.2 build=68b2bf5`;BLE `on=on adv=yes name=RF-Lab-1B59`,
  BLE MAC `50:78:7D:62:1B:5A`;GATT 服务 UUID `5A3D0001-7C1F…`。
- DIV Walk 扫描:屏幕 `BLE Scan (32)`(设备数上限 32),列表出现 `-66 RF-Lab-1B59`
  ([`2026-12-20-flipper-ble-c3-scan.png`](2026-12-20-flipper-ble-c3-scan.png));RPC 截屏模板定位到
  C3 行(索引 17,[`…-found.png`](2026-12-20-flipper-ble-c3-found.png))。
- DIV 按 OK 连接,终版日志:
  - `Connecting to 50:78:7D:62:1B:5A (type=0, if=3, name='RF-Lab-1B59')`
  - `GATTC CONNECT_EVT: conn_id=0, addr=50:78:7D:62:1B:5A` / `GATTC OPEN_EVT: status=0, conn_id=0`
  - `Service discovery complete: 3 services` / `MTU configured: 200`
  - 屏幕列出 `Generic Access`、`Generic Attribute`、`5A3D0001-7C1F…`
    ([`2026-12-20-flipper-ble-c3-connect.png`](2026-12-20-flipper-ble-c3-connect.png))。
  - 连接期间 C3 串口 `INFO` 显示 `adv=no`;BACK 断开(`GATTC DISCONNECT: reason=22`)退出后
    C3 `INFO` 恢复 `adv=yes`。
  - 退出后 `BLE Walk HAL stopped (free=68180)`、`Application stopped. Free heap: 82860`。
  - 证据:[`2026-12-20-flipper-ble-c3-connect.log`](2026-12-20-flipper-ble-c3-connect.log)。

### 3. DIV `wlan` STA ↔ C3 AP(中间固件 `45661096…`,wlan 代码与终版相同)

- DIV 通过 RPC 写入 SD 保存密码文件 `/ext/wifi/RF-Lab-1B59.txt`(文档中的 C3 AP 密码),
  `app_start("wlan")` → `Select Wifi` 扫描列出 16 个 AP → 选择索引 3 `RF-Lab-1B59`
  (SSID 页 `-48 dBm`,BSSID `50:78:7D:62:1B:59`,Channel 2,
  [`…-ssid.png`](2026-12-20-flipper-wifi-c3-ssid.png))→ RIGHT Connect(跳过了密码输入)。
- DIV 串口日志:
  - `wifi:connected with RF-Lab-1B59, aid = 1, channel 2, 40U, bssid = 50:78:7d:62:1b:59`
  - `wifi:security: WPA2-PSK, phy: bgn, rssi: -47`
  - `sta ip: 192.168.4.2, mask: 255.255.255.0, gw: 192.168.4.1`;`WlanHal: SNTP started (pool.ntp.org)`
  - 进入 `Network Scan / ARP Scan …` 界面([`…-conn.png`](2026-12-20-flipper-wifi-c3-conn.png))。
  - 测试中 BACK 离开该界面触发 `WlanHal: STA disconnected: reason=8` 并自动重连
    (`rssi: -48`,重新获得 `192.168.4.2`),无 panic。
- C3 串口 `INFO` 在连接时观察到 `clients=0` → `1`(会话内实时观察;C3 侧原始输出未单独落盘,
  以 DIV 日志与截屏为准)。
- 证据:[`2026-12-20-flipper-wifi-c3.log`](2026-12-20-flipper-wifi-c3.log)、
  [`2026-12-20-flipper-wifi-c3-scan.png`](2026-12-20-flipper-wifi-c3-scan.png)。
- 未验:ARP/端口/网络扫描实际结果、抓包/deauth/evil portal/SAE 等攻击场景、WebFS 传输、
  OTA 下载、STA 掉线回退行为。

### 4. DIV BLE Spam(Apple Device Popup)→ C3 临时 BLE 扫描器空口捕获

- C3 临时探针(仓库外 `/tmp/c3_ble_scan`,NimBLE-Arduino 1.4.2,只写 C3 `ota_0` 并擦 `otadata`;
  测试后已恢复,探针未进仓库):每 5 s active scan,打印 `SCAN_START/END` 与
  `DEV <addr> type=<t> rssi=<r> name=<n> adv=<hex>`。
- DIV 流程:`app_start("ble_spam")` → Spam → Apple Device Popup(默认 attack=0),OK 启动/停止。
  - 屏幕显示 `Apple Device / Device: Beats Studio 3 / Packets: 102 / Speed: 100ms`
    ([`2026-12-20-flipper-ble-spam-c3.png`](2026-12-20-flipper-ble-spam-c3.png))。
  - 日志:`Skipping SD UUID maps on no-PSRAM board`;`BLE spam HAL heap: free=71820 largest=31744`;
    `Spam thread started (attack=0)`;Cycle 1–3 `ok=1 len=31`(`AirPods Pro` / `AirPods Pro 2nd Gen` /
    `AirPods Pro 2nd Gen USB-C`);`Spam thread stopped, 172 packets`;
    `BLE spam HAL stopped (free=71820)`;`Application stopped. Free heap: 82876, min=6356`。
  - 证据:[`2026-12-20-flipper-ble-spam-c3.log`](2026-12-20-flipper-ble-spam-c3.log)。
- C3 扫描结果([`2026-12-20-flipper-ble-spam-c3-scanner.log`](2026-12-20-flipper-ble-spam-c3-scanner.log)):
  8 个扫描窗口共 314 条 `DEV` 行,其中 **164 条**为 Apple proximity 广播
  (`adv=1EFF4C00071907<devid_hi><lo>2055…`),源地址全部为随机地址 `type=1` 且每包变化,
  RSSI **-46 ~ -57 dBm**;覆盖 Flipper `ble_spam_build_apple_proximity` 表中全部 **27 个**
  Apple device ID:`0030,0055,0220,0320,0520,0620,0920,0A20,0B20,0C20,0E20,0F20,1020,1120,1220,
  1320,1420,1620,1720,2420,2520,2620,2820,2920,2B20,2C20,2F20`。
  (C3 扫描到的 164 条 < DIV 计数的 172 包,因扫描窗口只覆盖部分发射时间;27/27 ID 均被捕获。)
  样例行:
  `DEV c5:f3:79:87:6a:74 type=1 rssi=-54 name=- adv=1EFF4C00071907242055C192D60000522D56796291002F6757409C1454FB98`

### 5. DIV 锁屏菜单 Enable Bluetooth ↔ C3 扫描器捕获 Flipper BLE 串口广播

- 锁屏菜单(UP → OK “Enable Bluetooth”):DIV 日志 `Starting BLE stack...` →
  `Starting ble_profile_serial...` → `Bluetooth MAC: 80:45:6b:43:c1:e6` →
  `alloc name=Flipper Spark bonding=1 pairing=0` → `adv_config name_len=13 raw_len=22` →
  GATTS serial/DIS/BAS services started → `gap: advertising started`;锁屏菜单变为
  `Disable Bluetooth`([`2026-12-20-flipper-ble-serial-adv-lock.png`](2026-12-20-flipper-ble-serial-adv-lock.png))。
- C3 扫描器捕获 3 次广播(同一 MAC `80:45:6b:43:c1:e6`,type=0,rssi -62/-66):
  `adv=020106030380300E09466C697070657220537061726B`
  = Flags `06` + Complete 16-bit UUID **`0x3080`**(LE `80 30`)+ Complete Local Name
  **`Flipper Spark`**(`46 6C 69 70 70 65 72 20 53 70 61 72 6B`)。
  证据:[`2026-12-20-flipper-ble-serial-adv-c3.log`](2026-12-20-flipper-ble-serial-adv-c3.log)、
  [`2026-12-20-flipper-ble-serial-adv.log`](2026-12-20-flipper-ble-serial-adv.log)。
- 再次进入锁屏菜单 “Disable Bluetooth”:日志 `Stopping BLE stack...` →
  `ble_serial: gap: advertising stopped` → `BLE stack stopped`;RPC ping 正常、无 panic。

### 6. C3 备份/恢复与收尾状态

- 刷探针前整片备份:`/tmp/c3-before-ble-scan-2026-12-20.bin`,4,194,304 B,
  sha256 **`f29b6d667fb275fb744a2004391e9ddad60ca2ee9c2fb5d90a83c13004d45455`**。
- 恢复:`esptool write_flash 0x0 <backup>` 写 4,194,304 B(29.8 s,`Hash of data verified`);
  `verify_flash 0x0 <backup>` 全 4 MiB `-- verify OK (digest matched)`。
  证据:[`2026-12-20-flipper-c3-restore.log`](2026-12-20-flipper-c3-restore.log)、
  [`2026-12-20-flipper-c3-verify.log`](2026-12-20-flipper-c3-verify.log)。
- 恢复后 C3 串口:
  - `# RF-Lab fw=0.7.2 (ESP32-C3 + YS-RF34DL)` / `build=68b2bf5 ui=d0824ba5`;
  - `# ble on=on adv=yes conn=no name=RF-Lab-1B59 pin=set`;
  - `# net mode=sta ap_on=0 has_creds=1 ap=RF-Lab-1B59 ap_ip=192.168.4.1 clients=0
    sta=Mark sta_ip=192.168.5.159 rssi=-52`;
  - `# codebook ver=2 count=29/64 migrated=no`;并未执行 `WIFI CLEAR`,保存的 Wi-Fi 凭据/码库
    完整保留。恢复后按 RF-Lab STA 优先规则启动为 STA-only(`ap_on=0`),C3 正在连接 `Mark`
    (192.168.5.159);原本运行时的 AP 开启状态不属于 flash 备份内容。
    证据:[`2026-12-20-flipper-c3-status.log`](2026-12-20-flipper-c3-status.log)(PIN 行已脱敏)。
- DIV 收尾:全局 WiFi 与 Bluetooth 均已通过锁屏菜单关闭;RPC 会话已断开;测试写入的
  `/ext/wifi/RF-Lab-1B59.txt`(保存的 AP 密码)仍在 SD 上,可在文件浏览器删除。
- 设备当前运行固件:`86a01555587420ba0ef41d996318f70d7fb60f7191098f82c5aa4235e42bced4`。

## Unverified

- BLE 手机配对/绑定、Flipper BLE 串口 GATT 数据交互(仅验证广播与 C3 GATT 客户端服务发现;
  未用手机 App 连接或读写信道);BLE HID/BLE BadUSB。
- BLE Spam 其它场景(Pair Spam、Auto Walk、Tracker、Geiger、Airoha RACE)与其它攻击载荷;
  未能确认 C3 是否可接收/解析 Apple 广播之后的配对流程(仅抓广播)。
- `wlan` 攻击场景(ARP/端口/网络扫描实际结果、deauth/evil portal/SAE 等)、WebFS 传输、
  OTA 下载、STA 运行中掉线回退。
- 本轮未重测物理项:XPT2046 手势/阈值、长按 SELECT=Back、蜂鸣器/WS2812、IR 空口、
  Sub-GHz 其它协议/TPMS/多键/Jammer 实效、BadUSB 真实桌面注入、U2F REGISTER/AUTHENTICATE、
  USB-Storage 写/物理退出。
- 未重跑新的 30 min soak(本轮只做 BLE 定向重复生命周期与内存回归;上一轮 round 2 的
  30 min soak 记录保留在 [`2026-12-20-flipper-round2-soak30.md`](2026-12-20-flipper-round2-soak30.md))。
