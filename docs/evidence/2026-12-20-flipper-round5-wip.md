# 2026-12-20 · Flipper 移植 round 5 进度存档（WIP，未构建/未烧录新固件）

关联: [`2026-12-20-flipper-capability-matrix-r4.md`](2026-12-20-flipper-capability-matrix-r4.md)(r4,旧值不改) ·
[`2026-12-20-flipper-blehid-wifi-spam.md`](2026-12-20-flipper-blehid-wifi-spam.md)(r4 证据) ·
[`../02-plan.md`](../02-plan.md) §5.10

> **状态口径**: 本文件保存 round 5 的进行中进度。DIV 设备上仍运行 round 4 终版固件
> `furi_esp32.bin` 3,007,088 B / sha256 `b8f8dff4…09c7`。本轮还没有构建新固件、没有把候选
> 修复烧到 DIV、没有重跑回归。沙箱里已有 3 处候选代码修复(见 §4),并已写入补丁;它们
> **尚未编译/上机验证**。保存时主机未枚举到 `/dev/ttyUSB0`、`/dev/ttyACM*`,未再查询设备状态。

## 1. 本轮对端与临时探针（仓库外 → 已另存持久目录）

C3 备份: `/tmp/c3-before-ble-scan-2026-12-20.bin`(4,194,304 B, sha256
`f29b6d667fb275fb744a2004391e9ddad60ca2ee9c2fb5d90a83c13004d45455`) 已复制到
`~/DSH/Dev/rf-lab/div-backups/c3-pre-round5-2026-12-20.bin`(+ `.sha256`)。

C3 临时探针源码/脚本/已编译 bin 已保存到
`~/DSH/Dev/rf-lab/div-flipper-artifacts/c3-probes-2026-12-20/`(仓库外):

| 目录 | 作用 / 串口命令 |
|---|---|
| `c3_ble_probe/` | NimBLE-Arduino 1.4.2 外设: `periph`(GATT 服务 `5a3d0001-…` + 2 chars)、`racevuln`(服务 UUID `5052494d-2dab-0341-6972-6f6861424c45`)、`raceclean`、`tag <airtag\|smarttag\|tile\|applepp\|applenearby>`、`off`、`status`;编译 bin 543,728 B |
| `c3_wifi_probe/` | Arduino WiFi 探针(在 r4 基础上扩展): 原有 `scan/mon/ap/sta/staip/dhcptest/get/post/off/status`,新增 `apsta`(APSTA,DHCP/DNS/HTTP 桥接测试用)、`svr <port>`(HTTP/响应服务 + banner)、`dns <ip>`(UDP 53 A 记录应答)、`probe <ch> <ssid>`(Karma 定向 probe request)、`apw3`(WPA3 SoftAP 尝试)、`dhcptest` 解析 option 114;编译 bin 787,232 B |
| `c3_ble_scan/` | 原 NimBLE 广播扫描器(`DEV <addr> type rssi name adv=`),bin 533,440 B |
| `c3_hid_host/` | 原 ESP-IDF Bluedroid `esp_hid_host` 中心设备,bin 1,018,064 B |
| `scripts/` | 本轮 DIV 测试脚本(`ble_walk_test5.py`、`ble_autowalk_test.py`、`ble_tracker_test.py`、`ble_race_test.py`、`webfs_test.py`、`wifi_netscan_test.py`、`wifi_portscan_test2.py`、`hs_test.py`、`hs_ch_test2.py`、`sd_scan_test.py`、`wifi_scan0.py` 及模板匹配 helper) |

C3 操作提示: 打开 `/dev/ttyACM1` 会复位 C3(重新枚举),每次新脚本先等 ~2.2 s 再发命令;C3
目前最后烧入的是 `c3_wifi_probe`(仅写 app 到 `0x20000`,bootloader/分区表/NVS 未动)。
继续工作若需要恢复 RF-Lab 原固件:
`esptool --chip esp32c3 -p /dev/ttyACM1 -b 460800 write_flash 0x0
~/DSH/Dev/rf-lab/div-backups/c3-pre-round5-2026-12-20.bin` 后 `chip_id` 硬复位。

## 2. 本轮已实机验证（DIV 仍为 round 4 固件 `b8f8dff4…09c7`）

对端均为 C3 临时探针;原始日志/截图已复制到本目录 `2026-12-20-flipper-r5-*`。

### 2.1 BLE Walk — **works（完整 GAP/GATT 流程）**

- C3 `periph` 广播 `C3-GATT`(MAC `50:78:7D:62:1B:5A`,服务 `5a3d0001-7c1f-4b2a-9c3d-112233445566`,
  两个 `RWN` 特征值 `C3-READ-OK`/`C3-VAL2`)。
- DIV `BLE Spam → Walk` 扫描到 32 个设备(周边真实 BLE 很多),通过截图模板定位选中 `C3-GATT`;
  - 连接: `GATTC OPEN_EVT status=0`, `Service discovery complete: 3 services`, `MTU configured: 200`,
    `Found 2 characteristics` (截图显示 `5A3D0001-7C1F`,两行 `5A3D..5566 [RWN]`);
  - 读: C3 日志 `BLE_READ C1 len=11 val=43332D524541442D4F4B00`(`C3-READ-OK\0`);
  - 写: DIV `Write complete: status=0`, C3 `BLE_WRITE C1 len=1 val=01`;再读 C3 `BLE_READ C1 len=1 val=01`;
  - 退出: `BLE Walk HAL stopped (free=74856)`, `Application stopped. Free heap: 89900, min=10648`,无 panic/OOM。
- 证据: [`r5-ble-walk.log`](2026-12-20-flipper-r5-ble-walk.log)、
  [`r5-ble-walk-c3.log`](2026-12-20-flipper-r5-ble-walk-c3.log)、
  [`r5-ble-walk-services.png`](2026-12-20-flipper-r5-ble-walk-services.png)、
  [`r5-ble-walk-chars.png`](2026-12-20-flipper-r5-ble-walk-chars.png)、
  [`r5-ble-walk-detail.png`](2026-12-20-flipper-r5-ble-walk-detail.png)。

### 2.2 BLE Auto Walk — **works（连接 + 遍历 + CSV 落盘）**

- `BLE Spam → Auto Walk` 启动后 `BLE Walk HAL heap: free=70312 largest=21504`,
  `log opened, seen=0`;前 2 个周边未知设备(connect/discover_timeout)后于 6.0 s 连接 C3-GATT。
- C3: `BLE_CONNECT` → `BLE_READ C1 len=11 val=43332D524541442D4F4B00` →
  `BLE_READ C2 len=8 val=43332D56414C3200` → `BLE_DISCONNECT`;DIV `Found 2 characteristics`/`Found 1/2`
  对应各服务,`Auto-Walk worker stopped`,退出 `Free heap: 90076, min=3916`。
- SD `/ext/ble/auto_walk.csv` 读回 1,909 B / 23 行,含 C3 设备两行 `ok` 值
  `43332D524541442D4F4B` 与 `43332D56414C32`,另有前置设备(含 `FE95` 服务、`discover_timeout` 标记)。
- **限制**:Auto Walk 运行中 RPC 截屏被低堆 guard 拒绝(`start_stream failed status=1`),无运行中截图;
  日志与 CSV 为证。
- 证据: [`r5-auto-walk.log`](2026-12-20-flipper-r5-auto-walk.log)、
  [`r5-auto-walk-c3.log`](2026-12-20-flipper-r5-auto-walk-c3.log)、
  [`r5-auto-walk.csv`](2026-12-20-flipper-r5-auto-walk.csv)。

### 2.3 BLE Tracker(5 类追踪器广告 + Geiger) — **works**

C3 依次发 `tag <kind>`(有效 AD payload 见 [`r5-tracker-c3.log`](2026-12-20-flipper-r5-tracker-c3.log)),
DIV `BLE Spam → Tracker` 每次均识别并显示:

| kind | C3 payload(AD) | DIV 列表(截图) | 结果 |
|---|---|---|---|
| `airtag` | `020106 07FF4C 0012 19AABB 0709 C3-TAG` | `AirTag 1B:5A -65/-57` + 其它真实 AirTag | 通过 |
| `smarttag` | `020106 05FF75000102 0709 C3-TAG` | `SmartTag 1B:5A -65/-58` | 通过 |
| `tile` | `020106 0303EDFE 0709 C3-TAG` | `Tile 1B:5A -58/-58` | 通过 |
| `applepp` | `020106 05FF4C000702 0709 C3-TAG` | `AirPods Pro 1B:5A -65/-58` | 通过 |
| `applenearby` | `020106 05FF4C0010AA 0709 C3-TAG` | `iPhone/Watch 1B:5A -59/…` | 通过 |

- 进入 Geiger: `HUNT 50:78:7D:62:1B:5A`,`HOT -58 dBm`(airtag/applepp)、`WARM -63 dBm`(tile),
  RSSI 条随距离更新;日志 `BleTrackerGeiger: speaker acquired`(5 轮均获取扬声器)。
- 每次退出 `BLE Walk HAL stopped (free≈77500)`, `Application stopped. Free heap: 89924, min≈16908–17016`,
  无 panic/OOM;5 轮均在 C3 重发广告后重新扫描进入。
- 证据: [`r5-tracker.log`](2026-12-20-flipper-r5-tracker.log)、
  [`r5-tracker-c3.log`](2026-12-20-flipper-r5-tracker-c3.log)、
  5 张列表截图 `r5-tracker-{airtag,smarttag,tile,applepp,applenearby}-list.png`、
  `r5-tracker-{airtag,tile}-geiger.png`。

### 2.4 Airoha RACE 检测器 — **发现真实缺陷（误报 Clean）**

- C3 `racevuln` 提供真实 RACE 服务 `5052494d-2dab-0341-6972-6f6861424c45`;DIV `BLE Spam → Airoha RACE`
  列表识别 `C3-RACE-V`,选中按 OK 探测:C3 日志 `BLE_CONNECT`→3 services 发现→`BLE_DISCONNECT`;
  **但 DIV 界面状态仍为 `-`(Clean),不是 `V`(Vulnerable)**(截图 `r5-race-probed.png`)。
- 根因(已定位): `applications/main/ble_spam/scenes/scene_race_detector.c` 的
  `RACE_UUID_DEFAULT[16]` 注释写 `…6F6861424C45`,但数组第 4 字节填了 `0x41` 而正确反转字节应为
  `0x61`(`45 4C 42 61 68 6F 72 69 41 03 AB 2D 4D 49 52 50`) → 真实 RACE 服务永远不匹配。
- 候选修复已写入沙箱/补丁(未构建/未重测)。本轮只测了 vulnerable 方向,clean 状态用正常 GATT 服务应保持 `-`;
  修复后需要重跑 `racevuln`→`V`。
- 证据: [`r5-race.log`](2026-12-20-flipper-r5-race.log)、
  [`r5-race-c3.log`](2026-12-20-flipper-r5-race-c3.log)、
  [`r5-race-scan.png`](2026-12-20-flipper-r5-race-scan.png)、
  [`r5-race-probed.png`](2026-12-20-flipper-r5-race-probed.png)。

### 2.5 WiFi STA 连接 + ARP/网络扫描 — **works**

- C3 开开放 AP `DIV-NET-AP`(ch1, 192.168.4.1);DIV `wlan → Select Wifi` 扫描后选中该 AP →
  `Connect`(open)成功,进入 Network Scan:
  - 截图 `r5-netscan-arp.png`: `Network Scan / ARP Scan ...`;
  - 完成后 LAN 列表 `r5-netscan-lan.png`: `4.1 Router VIP`(192.168.4.1 被识别为网关 Router);
  - 日志 `Application stopped. Free heap: 50616, min=13928`,无 panic/OOM。
- 注意: 连接成功后 WiFi 全局保持(`wifi_mark_connected`),退出 app 后再开 `wlan` 会直接显示
  `DIV-NET-AP Attack` 主菜单(不是 Select Wifi);测试脚本需按当前连接状态导航。
- 证据: [`r5-netscan.log`](2026-12-20-flipper-r5-netscan.log)、
  [`r5-netscan-c3.log`](2026-12-20-flipper-r5-netscan-c3.log)、
  `r5-netscan-{select,arp,lan}.png`。

### 2.6 端口扫描 — **works（Port 80 OPEN，抓到 banner）**

- 同一 C3 AP 上 `svr 80`(收到连接后返回 `HTTP/1.1 200 OK`);DIV 从 LAN 选中 `4.1 Router` → 长按 OK
  `Actions` 菜单 → `Ports`(截图 `r5-portscan-ports-menu.png`)→ 扫描:
  - DIV 日志 `I (27756) WlanPortscan: Port 80 OPEN (HTTP) banner='HTTP/1.1 200 OK'`;
  - C3 日志 `SVR_REQ client=192.168.4.2 port=54950 first=`(banner 在 scanner 主动 HEAD 前先到)。
- 运行时/保存时中断: 结果页截屏流请求(`cmd_id=32`)在保存时被中断,故没有结果页截图;日志足以
  证明端口发现与 banner 抓取。其它 18 个端口未列出(日志无 OPEN)。
- 证据: [`r5-portscan.log`](2026-12-20-flipper-r5-portscan.log)、
  [`r5-portscan-c3.log`](2026-12-20-flipper-r5-portscan-c3.log)、
  `r5-portscan-{dev,ports-menu}.png`。

## 3. 本轮发现但尚未通过的项（测试未完成/等待修复后重测）

### 3.1 Handshake Capture(target 模式 & channel 模式) — **零抓包**

- 目标 C3 RF-Lab 原固件重连 Mark AP(`BSSID E2:90:1E:28:50:19`, ch2, RSSI -24 dBm):
  - target 模式: DIV `wlan → Select Wifi → Mark → Attack → Capture Handshake`,页面显示
    `Capturing 00:21`,M1–M4/B 均未点亮;`/ext/wifi/handshakes/Mark.pcap` 仅 24 B(pcap 头);
  - channel 模式(UP 到 ch2)再触发 C3 `RESET` 重连:日志 `wifi:ic_enable_sniffer`/`ic_disable_sniffer`
    成对出现,仍无 pcap 数据;C3 侧确认 `# net LAN OK 192.168.5.159`(已重连 AP)。
- 初步根因假设(未证实): `wlan_hal_set_channel()` 在 STA 模式/未连接时下发 `esp_wifi_set_channel`
  可能被驱动忽略(调用发生在 promiscuous 开启之前),导致 sniffer 实际停留在扫描后的旧信道,
  Mark ch2 的 beacon/EAPOL 收不到。
- 沙箱候选修复: `WCMD_SET_CHANNEL` 记录目标信道并打印 set/get 结果;`WCMD_SET_PROMISC` 开启
  promiscuous 后再次 `esp_wifi_set_channel(target)` 并打印实际 current channel。**未构建/未验证**。
- 重测方式: 恢复 C3 RF-Lab 备份(自动连 Mark),DIV 跑 Capture Handshake,`RESET` C3 触发重关联,
  检查 pcap 中 M1/M2/M3/M4 与 `*** Handshake complete ***`。
- 证据: [`r5-handshake.log`](2026-12-20-flipper-r5-handshake.log)、
  [`r5-handshake-c3.log`](2026-12-20-flipper-r5-handshake-c3.log)、
  [`r5-handshake-channel.log`](2026-12-20-flipper-r5-handshake-channel.log)、
  [`r5-handshake-capturing.png`](2026-12-20-flipper-r5-handshake-capturing.png)。

### 3.2 Smart Deauth — **no-PSRAM + RPC 活跃时 wifi_init OOM**

- 从 `wlan` 主菜单直接进入 `Smart Deauth`(未先开 WiFi)并启动任务:
  `SmartDeauth: Task started` → `WlanHal: pre-init heap: int_free=22224 int_largest=14336 dma_largest=14336` →
  `E WlanHal: wifi_init: ESP_ERR_NO_MEM (int_free=21696 int_largest=7168 dma_largest=6400)` →
  `SmartDeauth: start failed` / `Task exit`。无 panic;退出 `Free heap: 62496, min=8296`。
- 根因: `wlan_smart_deauth_start()` 在 WiFi 初始化前分配两份 13×`SdChannelInfo`(每份含
  `clients[32]`)+ 10 KiB 任务栈,把 DMA-capable 堆最大块压到 7,168 B,`esp_wifi_init` 失败。
- 沙箱候选修复: no-PSRAM 把 `SD_MAX_CLIENTS` 32→16 / `SD_MAX_CH_CLIENTS` 32→8、
  `SD_TASK_STACK` 10240→8192;scene 进入时先 `wlan_hal_start()` 再 `wlan_smart_deauth_start()`。
  **未构建/未实测**。修复后需验证 scan、选择 C3 AP、Attack 发帧计数、Monitor、退出 heap。

### 3.3 Web-Filesystem — **AP 启动成功但 HTTP 发送失败（DMA 堆/esp_http_server）**

- Dedicated AP 模式(`ssid=WebFS-Test`, open, 192.168.4.1)启动成功,截图显示
  `http://192.168.4.1`, C3 作为 STA 获得 192.168.4.2,`Clients: 1` 显示正常。
- 请求结果: `GET /` 返回 0 字节;DIV `httpd_sock_err: error in send : 11`(EAGAIN,重复);
  后续 `/api/list`、`/api/upload`、`/api/download` 连接失败;`/api/rename` 返回 500
  `invalid name/path`(源文件未上传成功);退出 `Free heap=73964, min=332`;无 panic/assert。
- 根因与 Evil Portal round4 相同类: no-PSRAM 下 `esp_http_server` 6 KiB 内部栈 + chunked 多次小
  send 耗尽 DMA-capable 堆,WiFi TX 失败。尚未修复。
- 下一步候选方案: 参考 Evil Portal 改为本地 raw-socket 最小 HTTP server(任务栈放 RTCRAM,
  1 监听 + 1 客户端,响应一次头+Content-Length 或 Connection: close,上传/下载流式 512B),
  AP 初始化 `dynamic_tx_buf_num` 2→4;**尚未改代码**。
- 证据: [`r5-webfs.log`](2026-12-20-flipper-r5-webfs.log)、
  [`r5-webfs-c3.log`](2026-12-20-flipper-r5-webfs-c3.log)、
  `r5-webfs-{info,clients}.png`。

### 3.4 尚未跑到的 WiFi 项

`Deauth All`、`SAE Flood`、Evil Portal `Router verify` / `Karma` / `Bridge`(NAPT+DNS 转发)/
DHCP option 114、`OTA`(下载+sha/写入/切换槽)、STA 掉线/重连回退、WebFS STA 模式及全部文件 API。
C3 探针已为这些准备: `apw3`、`apsta`、`svr`、`dns`、`probe`、`dhcptest opt114`,
但尚未执行。

## 4. 沙箱候选修复（未构建、未烧录、未验证）

`/tmp/fzres/f32/f32` 当前 diff 相对 r4 增加 5 个 tracked 文件:

1. `applications/main/ble_spam/scenes/scene_race_detector.c`: `RACE_UUID_DEFAULT[3] 0x41→0x61`
2. `components/wifi/wlan_hal.c`: 信道目标记录 + set/get 日志 + promiscuous 启用后重设信道
3. `applications/main/wlan_app/wlan_smart_deauth.h`: no-PSRAM `SD_MAX_CLIENTS=16`/`SD_MAX_CH_CLIENTS=8`
4. `applications/main/wlan_app/wlan_smart_deauth.c`: no-PSRAM `SD_TASK_STACK=8192`
5. `applications/main/wlan_app/scenes/scene_smart_deauth.c`: 进入 scene 先 `wlan_hal_start()`

补丁 `firmware-flipper/patches/0001-esp32div-board.patch` 已更新为 **90 files / 5,710 lines /
245,324 B** (含上述候选修复;未做 clean apply 复验)。旧 r4 补丁(89 files / 5,597 lines /
240,193 B, sha256 `a7c32174…4ac8`)仍在 git 历史 `157537d`。

## 5. 继续工作队列

1. 设备重新接入后先确认 `/dev/ttyUSB0`、`/dev/ttyACM1`、DIV RPC;C3 若需 RF-Lab 对端先用
   `div-backups/c3-pre-round5-2026-12-20.bin` 恢复。
2. 构建沙箱 `idf.py -B build_div_541 ... build`;修编译问题;生成新 `furi_esp32.bin`、更新
   `div-flipper-artifacts/` 与 SHA256SUMS,再烧 DIV `ota_0`(不动 NVS)。
3. 重测: RACE `racevuln`→V;Smart Deauth scan/attack/monitor;Handshake pcap M1–M4。
4. 实现/修复 WebFS raw HTTP server;实现 Evil Portal DHCP option 114(可用
   `esp_netif_dhcps_option(..., ESP_NETIF_CAPTIVEPORTAL_URI, "http://192.168.4.1", len)`,参考 IDF
   `examples/protocols/http_server/captive_portal`);再跑 Router verify/Karma/Bridge/OTA/Deauth All/
   SAE Flood/STA 回退。
5. 全部完成后更新 capability matrix r5 + 新 evidence;不要改本文件以外的旧证据数值;不要提交固件二进制。

## Unverified（仍未覆盖）

- 真机手机/PC 侧: BLE HID 配对/HID 报告、BLE Spam 弹窗、Evil Portal captive portal 弹窗(需要真实
  手机/PC;当前主机无蓝牙控制器、无 WiFi 网卡、无 adb 设备)。
- 物理/外设项、IR 空口、Sub-GHz 其它协议/TPMS/Jammer 实效、BLE 串口 GATT 实际数据交互、
  BadUSB 真实桌面注入、U2F REGISTER/AUTHENTICATE、USB-Storage 写入、Game/JS/FAP 等未在本轮测。
- C3 当前最后状态为 `c3_wifi_probe`;DIV 当前最后状态为 round4 固件下的 `wlan` 测试会话。
