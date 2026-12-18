# div.52 — 全部桥接工具/主动射频真机验证与修复

日期: 2026-12-19
分支: `hw/esp32div`
固件: `0.8.0-div.52`
最终干净构建提交: `48a00fb` (`git log -1`)
硬件: DIV V2 (`/dev/ttyUSB0`) + C3 测试对端 (`/dev/ttyACM0`, 临时 BLE/WiFi 测试固件, 验证后恢复原固件)

## Build

```bash
~/.platformio/penv/bin/pio run -d firmware-div -e div
python3 firmware-div/scripts/check_size.py
sha256sum firmware-div/.pio/build/div/firmware.bin
```

- `SUCCESS` (clean tree `48a00fb`)
- RAM: `172848 / 327680` = **52.7%** (修复前 60.7%)
- Flash: `2028141 / 3342336` = **60.7%**
- app: `2,028,512 B / 3,342,336 B` = 60.7% (上限 70%)
- `firmware.bin` sha256=`7f3d38e9a45264a5a5a2eb636135a8e3d48d907c3279e45120159f8deb1c9944`
- 设备 `hello`: `{"fw":"0.8.0-div.52","build":"48a00fb"}`。

## Host

```bash
./firmware-div/tools/div_host_test.sh
python3 firmware-div/tools/div_contract_test.py
```

- `div_host_test.sh`: **PASS**(36 个 Flipper 协议、`.sub` Key/RAW、envelope)
- contract: **PASS**, `49 tools`, `legacy=14`, `desc=23656 B` (24 KB 预算内)

## 本轮发现并修复的缺陷

1. **BLE 广播工具定时器未初始化**: `ble.spoofer/sour_apple/airtag_spoof`
   调用 `startAdv()` 时只设了 `s_startMs`，而 tick/finish 使用 `s_advStartMs`(0)，
   导致启动即触发 60 s 限时、完成事件 ms 显示开机时长，广播只发 1 次。
   已在 `startAdv()` 设置 `s_advStartMs = millis()`。
2. **BLE 仿冒广播泄露控制广播名**: `adv->reset()` 不清控制器 scan-response buffer，
   仿冒期间 scan response 仍带 `RF-Lab-DIV`。已 `setName("")`、`setScanResponse(false)`、
   `setScanResponseData(empty)`。C3 扫描确认仿冒 raw 中不再出现控制名。
3. **WiFi 工具启动/停止破坏驱动**:
   - `WiFi.disconnect(true,true)` / `softAPdisconnect(true)` 会触发
     `esp_wifi_deinit()`; BLE 活跃时它超时并留下 Arduino `lowLevelInitDone=true`
     但驱动已停的状态，下一次 AP 启动在 `ieee80211_hostap_attach` panic。
     现改为 `disconnect(false,true)`/`softAPdisconnect(false)` 并保持 STA idle，
     不再把 WiFi 切到 `WIFI_OFF`。
   - WiFi 工具启动前先停 BLE 控制广播(`divble::setAdvertiseOverride(true)`),
     结束时恢复控制广播。
   - Portal 需要 AP netif/DHCP 显式启动。真正根因是内存压力：上游
     `PacketMonitor` 在 S3 上把 ~24 KB PCAP slot pool 放在 `.bss`，BLE+AP 时
     heap 只剩 ~6.7 KB，DHCP/HTTP/DNS/ARP 全部因内存不足失败。
     已将 PCAP pool 改为仅在 PCAP 录制启动时动态分配，静态 RAM 从 60.7% 降到 52.7%，
     portal 启动后 heap ~29 KB。
4. **ARP 扫描字节序错误**: `(uint32_t)WiFi.localIP()` 得到 link-order 字节，
   直接做 `&mask`/加法会按错字节递增，扫不到真实主机。已改为 host-order 计算、
   `IP4_ADDR()` 还原后再调用 `etharp_request/etharp_find_addr`。
5. **串口 JSON 事件缓冲过小**: `div_debug.cpp` 事件缓冲 320 B，长 capture done 事件
   (`proto/key/fbits`) 被 `eventJson()==0` 静默丢弃。已扩到 512 B；315 MHz 抓包
   done 事件现在完整输出。
6. **WPS 扫描静态 RAM**: `wifi_ap_record_t s_wpsRecs[32]` 改为扫描期间临时分配
   (约省 2.5 KB 静态 RAM)。

## Device — BLE (C3 作为独立 BLE 中心/扫描器)

C3 临时测试固件使用 NimBLE-Arduino，验证后已恢复原 RF-Lab C3 固件 + NVS 备份。
`ble.spoofer/sour_apple/airtag_spoof` 用 C3 被动扫描;控制信道用 C3 GATT client。

| 测试 | 原始结果 |
|---|---|
| BLE 控制信道(真实 GATT) | `BLECONN OK mtu=255`;收到 `hello`、`auth ok=1`(PIN 1234)、`tools` 分页、`cmd` 拒绝 `code=8 why=arm` |
| `ble.spoofer device=1` | C3 收到 70 条仿冒广播;mfg `4c000719...`;不再有 `RF-Lab-DIV` 名字/控制 scan response |
| `ble.sour_apple` | mfg `4c000f05c1...`;done `tx=24` |
| `ble.airtag_spoof model=airtag` | mfg `4c0007190500...`;done `tx=19` |
| `ble.skimmer` | C3 伪造 `HC-05`;DIV done `OK skimmer hits=1 events=51` |
| `ble.airtag_sniff` | C3 伪造 Apple FindMy(`4c0012a1b2`);DIV 事件含 `FindMy`;done `hits=3 events=68` |
| `ble.scan` / `ble.sniffer` | C3 广播 HC-05 时 `ble.scan devices=32`;sniffer 事件含 `50:78:7D:62:1B:5A -53 HC-05` |
| `ble.jammer mode=ble` | C3 BLE 扫描(排除 DIV 自身)非 DIV 广播 3 s 内 25 条 → 11 条;弱/少设备可闻 |

## Device — WiFi

C3 临时测试固件提供独立 SoftAP/STA/HTTP/DNS/promiscuous monitor/原始 deauth 注入。
验证后 C3 已恢复原固件并重新连上 `Mark`(codebook 29)。

| 工具 | 原始结果 |
|---|---|
| `wifi.packet_monitor` | `OK packet_monitor frames=95 rssi=-56`;周期 `RX ch=2..8` 事件 |
| `wifi.deauth_detect` | C3 注入 deauth(通道 1、600 帧覆盖 10 s);DIV 事件 `RX deauth AA:BB:CC:DD:EE:01 rssi=-41`;done `deauths=33 events=4` |
| `wifi.beacon_spam ch=1` | C3 monitor 1.2 s 内 `beacons=324`,SSID 列表包含全部上游 37 个内置名 |
| `wifi.probe_flood ssid=FinalProbe ch=1` | C3 monitor `probes=103,last_probe=FinalProbe`;done `tx=107` |
| `wifi.deauth target=<C3 AP>` | 先 `wifi.scan` + `WIFI ROWS` 确认 C3 AP 是索引 3;BSSID `50:78:7D:62:1B:59`;C3 monitor `deauths=27,last_deauth=50:78:7D:62:1B:59` |
| `wifi.captive_portal ssid=FreeWiFi ch=1` | C3 STA `ip=192.168.4.10`;`HTTP RESP HTTP/1.1 200 OK` + `<h3>Connected</h3>`;`DNS A 192.168.4.1`;DIV `clients=1 creds=1`,done `creds=1` |
| `wifi.karma ssid=KarmaAP ch=1` | C3 STA `ip=192.168.4.10`;HTTP 200;DNS A 192.168.4.1;DIV done `clients=1 creds=1` |
| `wifi.arp_scan ssid=RL-ARP` (C3 AP) | 成功加入 C3 SoftAP;lwIP ARP sweep `OK arp_scan hosts=1` |
| `wifi.wps_scan` | done `OK wps_scan count=0`;当前环境无 WPS AP(见 Unverified) |
| `wifi.hidden_ssid target=<C3 hidden AP>` | C3 monitor `deauths=36, disassocs=18, last_deauth=50:78:7D:62:1B:59`;DIV done `hits=0 mgmt=56`(无第三方 STA,未触发 reveal) |

## Device — Sub-GHz (C3 原固件/YS 模块作为对端)

| 测试 | 原始结果 |
|---|---|
| C3 `SEND 21`(315 MHz 5555034B)→ DIV capture | DIV done `pulses=50 frames=1 decoded`, `code=555503 bits=24 proto=Princeton key=0000000000555503` |
| DIV `subghz.replay freq=315 repeat=10` → C3 | C3 `MON RX` 收到 `FD F3 03 55 55 03 4C DF`,解码 `RX id=21 band=315M code=5555034C`;DIV done `pulses=50 freq=315.000 x10 chunked` |
| `subghz.jam_detect`(C3 `LONG 1` 433.92 载波) | DIV `RX jam rssi=-52 duty=100%` 连续事件;stop 后 done `duty=95%` |
| `subghz.jammer` cont/noise | 启动/停止、状态与 tx 事件正常;C3 YS 模块 `MON`/`INFO` 无解调输出(只有内部状态/CC1101 TX 路径证据) |
| `subghz.brute` brute/debruijn | 启动/停止、index/total 递增正常;C3 YS 模块不解调任意测试码 |

## Device — NRF24

| 测试 | 原始结果 |
|---|---|
| `nrf.scanner` start/stop | `OK stop peak_ch=0 peak=3` |
| `nrf.esb_sniff` sniff/stop | `OK stop packets=0`(2 s 被动窗口) |
| `nrf.mousejack_scan` | 较早构建 `850b91d` 上 `packets=363 devices=1 vuln=1`;最终构建 `48a00fb` 当前选到 radio `#1@16M`,2–4 s 窗口 `packets=0 devices=0`(见 Unverified) |
| `nrf.mousejack_inject` | 未向未知设备注入(见 Unverified) |
| `nrf.esb_replay` | 较早构建 capture `heard=8 saved=8`;replay 状态机完成 4 burst;最终构建 capture 窗口 `heard=0 saved=0` |
| `ble.jammer mode=ble` | C3 BLE 扫描非 DIV 广播 25→11(3 s 窗口) |
| `nrf.proto_kill mode=ble` | C3 BLE 扫描非 DIV 广播 20→14(3 s 窗口) |

## 临时测试对端恢复

- C3 原固件已重新写入 `0x20000`,并恢复 `/tmp/c3_nvs.bin` 到 `0x9000`。
- 恢复后 `INFO`: `fw=0.7.2 build=68b2bf5`, `net mode=sta sta=Mark sta_ip=192.168.5.159`,
  `ble name=RF-Lab-1B59`, `codebook ver=2 count=29/64`。
- C3 测试期间未修改仓库 `firmware/` 或 master 分支源码。

## Unverified / 硬件或环境限制

- **`subghz.jammer` 的频谱压制效果**缺独立 433 MHz 接收机/频谱仪:C3 的 CC1101 在本机不可用
  (`CC1101 INFO` part=0),YS 模块不解调连续噪声;仅验证启动/停止、tx 状态与 CC1101 STX/GDO0 路径。
- **`subghz.brute` 的空口可解码性**未验证(YS 模块不解调任意 brute 码);仅验证状态机、index/total。
- **`nrf.mousejack_inject`**:未找到明确属于操作者的 MouseJack 目标;未向未知 2.4G 设备注入。
  只验证了参数/门控与 `mousejack_scan` 历史目标发现。
- **`nrf.esb_replay replay` 的空口接收端**缺第二个 nRF24 接收器(本机 #1 在最终窗口 capture=0;
  较早 #2/#3 曾捕获 8 包并完成 replay 状态机)。未把“发出 4 burst”写成“对端收包”。
- **`nrf.protokill` 非 BLE 模式**和 **`ble.jammer` 的连续压制频谱**未做外部测量;只有 BLE 广播减少的
  间接观察。
- **`wifi.wps_scan` 正向检出**未测试:当前环境没有 WPS AP,结果为 `count=0`。
- **`wifi.hidden_ssid` 的 SSID reveal**未测试:只有 C3 AP + DIV 两块 WiFi 设备,缺第三个 STA 触发
  probe/association;已验证 DIV 发出的 deauth/disassoc 帧正确指向隐藏 AP BSSID。
- **`wifi.karma`** 仍是共享 AP+DNS+HTTP 门户路径,不做 probe 嗅探后切换 SSID(计划中已记录的范围/简化)。
- `wifi.packet_monitor` 不做 PCAP 文件落盘;portal 凭据只保存在 RAM。
- 手机/Android/Watch 未在本轮上机手机 BLE 复测(环境无 adb 设备);使用 C3 NimBLE GATT client
  验证了当前 `div.52` 的 BLE 控制信道(MTU 255/auth/hello/tools/cmd)。
- `ble.ducky`、`rfid.*`、`gps.*`、`tools.serial/firmware_update/touch_calib` 仍为范围外 LEGACY。

## 许可提醒

**DIV 分支仍直接包含 GPL-3.0 Flipper Zero `lib/subghz` 代码;私有自用可行,公开分发前需整分支满足
GPL-3.0 并解决 RF24(GPL-2.0-only)× arduinoFFT(GPL-3.0)冲突。** 本轮对上游 `wifi.cpp` 的修改
(PCAP pool 动态分配)仍属 MIT 代码;未改 C3 master。
