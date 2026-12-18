# div.51 — tool bridge batch (BLE / NRF / WiFi) + 36 Flipper protocols

日期: 2026-12-19
分支: `hw/esp32div`
固件: `0.8.0-div.51`
最终提交: `03fd9bc` (含 B10–B13)
硬件: DIV V2, `/dev/ttyUSB0`

## Build

命令:

```bash
~/.platformio/penv/bin/pio run -d firmware-div -e div
python3 firmware-div/scripts/check_size.py
sha256sum firmware-div/.pio/build/div/firmware.bin
```

结果:

- `SUCCESS` (clean tree `03fd9bc`)
- RAM: `199040 / 327680` = **60.7%**
- Flash: `2027305 / 3342336` = **60.7%**
- app 体积: `2,027,664 B / 3,342,336 B` = 60.7% (check_size 上限 70%)
- `firmware.bin` sha256=`a2bb0586a4fa15c07235275109869cf391c94c8b25d9bdf138ddc25f0eb37c08`
- CI: GitHub Actions **DIV build** run `50363236064`(head `449fb40`,2026-12-19)成功
  (2m20s;Host tests / Contract+token gates / Core host tests / partition / Build env:div /
  App size budget 全绿)。
- 串口 OTA: `verify ok slot=app0`, 69.5 s;重启后 `hello` 回
  `{"fw":"0.8.0-div.51","build":"03fd9bc"}`。

## Host

```bash
./firmware-div/tools/div_host_test.sh
python3 firmware-div/tools/gen_tools_header.py --write
python3 firmware-div/tools/div_contract_test.py
```

- `div_host_test.sh`: **PASS**。包含 `div_brute`、Flipper Sub-GHz wrapper
  (36 协议、Key/RAW `.sub` 往返)与 envelope 测试。
- contract: `49 tools`, `legacy=14`, `desc=23656 B` (24 KB 预算内),
  cats/danger 计数不变。
- 本轮桥接: `subghz.jammer`/`subghz.brute` (B10), BLE 5 个 (B11),
  NRF/`ble.jammer` 5 个 (B12), WiFi 10 个 (B13)。

## Device (免射频为主)

`div_console.py --port /dev/ttyUSB0 ...` 实测(原始输出节选):

### 被动监听/接收(不主动发射)

| 工具 | 命令 | 结果 |
|---|---|---|
| `wifi.packet_monitor` | `start` 1.5 s → `stop` | `done`: `OK packet_monitor frames=95 rssi=-56`;事件 `RX ch=2..8` |
| `wifi.deauth_detect` | `start` 1.5 s → `stop` | `done`: `OK deauth_detect deauths=0 events=0` |
| `ble.airtag_sniff` | `start` 1.2 s → `stop` | `done`: `OK airtag_sniff hits=4 events=5`;观察到 `FindMy` 广播 |
| `nrf.mousejack_scan` | `scan` 1.0 s → `stop` | `done`: `OK scan packets=363 devices=1 vuln=1` |
| `nrf.esb_replay` | `capture` 1.0 s → `stop` | `done`: `OK capture heard=8 saved=8` |

### 危险门控/参数校验(均不应发射)

| 命令 | ack |
|---|---|
| `ble.spoofer start` (无 arm) | `ok=0 code=8 why=arm` |
| `subghz.jammer start` (无 arm) | `ok=0 code=8 why=arm` |
| `subghz.brute start` (无 arm) | `ok=0 code=8 why=arm` |
| `nrf.proto_kill start` (无 arm) | `ok=0 code=8 why=arm` |
| `ble.jammer start` (无 arm) | `ok=0 code=8 why=arm` |
| `ble.sour_apple start` (无 arm) | `ok=0 code=8 why=arm` |
| `ble.airtag_spoof start` (无 arm) | `ok=0 code=8 why=arm` |
| `wifi.beacon_spam start` (无 arm) | `ok=0 code=8 why=arm` |
| `wifi.captive_portal start` (无 arm) | `ok=0 code=8 why=arm` |
| `wifi.karma start` (无 arm) | `ok=0 code=8 why=arm` |
| `wifi.probe_flood start` (无 arm) | `ok=0 code=8 why=arm` |
| `nrf.esb_replay replay` (无 arm) | `ok=0 code=8 why=arm` |
| `wifi.arp_scan start --arm --confirm start` (缺 ssid) | `ok=0 code=5 why=param:ssid` |
| `wifi.deauth start --arm --confirm start` (无扫描表) | `ok=0 code=5 why=param:target` |
| `wifi.hidden_ssid start --arm --confirm start` (无扫描表) | `ok=0 code=5 why=param:target` |
| `nrf.mousejack_inject inject --arm --confirm inject` (无目标) | `ok=0 code=5 why=param:target` |
| `ble.ducky open` | `ok=0 code=16 why=legacy`(按范围外保留 LEGACY) |
| `wifi.arp_scan stop` / `stop` 重复 | `ok=1 code=0`(幂等) |

### 观测与环境

- `wifi.packet_monitor` 在最终固件 `03fd9bc` 上抓到了真实 WiFi 帧(每 500 ms 事件);
  `wifi.deauth_detect` 在 1.5 s 窗口内无 deauth 帧,`deauths=0`。
- `ble.airtag_sniff` 在最终固件上仍能解析到周边 `FindMy` 广播。
- `nrf.mousejack_scan` 在最终固件上收到 363 个包并分类出 1 个漏洞型设备;
  `nrf.esb_replay capture` 收到 8 个包并保存 8 个。
- 说明:B12 的门控探测期间(较早的 `850b91d` 构建),`nrf.esb_replay replay --arm
  --confirm replay` 因当时已有 8 个捕获而实际完成了 4 个 burst 的 2.4 GHz 发射。
  这不是有计划的空口验证,未做接收端闭环确认;仅记录为发生过的事实。
- 本轮没有运行主动发射型 WiFi/Sub-GHz/BLE/NRF 攻击工具的功能验收。

## 范围与简化说明

- 桥接后仍为 LEGACY 的 14 条(明确范围外,见 `docs/02-plan.md` §5.9.6):
  - `ble.ducky`:DIV 是 BLE-only 控制通道;HID 需要独立 GAP 角色/配对,会与
    RF-Lab 控制 GATT 冲突;脚本执行同时耦合 TFT。保留旧菜单入口。
  - `rfid.*` 8、`gps.*` 2:硬件不在位(`cap_missing`)。
  - `tools.serial`、`tools.firmware_update`、`tools.touch_calib`:本地 TFT/USB 运维,
    不属于客户端命令契约。
- 有意简化(代码注释/计划已记):
  - `wifi.karma`:共享 AP + DNS + HTTP 门户路径;不做 probe 嗅探后换 SSID。
  - `wifi.packet_monitor`:被动信道活动/RSSI 统计;不做 PCAP/SD 落盘。
  - `wifi.captive_portal`:AP + DNS wildcard + HTTP 表单采集,凭据只在 RAM 保存。
  - `nrf.mousejack_scan`:常驻 promiscuous 地址 + 上游分类/地址派生;非完整 TFT 扫描 UI。
  - `nrf.esb_replay`:捕获 8 条、固定 4 burst;32 字节定长载荷。
  - `ble.spoofer`:静态广播数据;`sour_apple`/`airtag_spoof` 周期重发。
- 许可提醒仍有效:**DIV 分支已直接引入 GPL-3.0 Flipper 代码;私有自用可行,
  公开分发前需整分支满足 GPL-3.0 并解决 RF24 (GPL-2.0-only) × arduinoFFT (GPL-3.0)
  冲突。** 本次桥接继续使用既有 vendored 上游代码,未改 C3 master。

## Unverified

- 所有主动发射/攻击型工具的空口效果(未指定在场操作者):
  `subghz.jammer`, `subghz.brute`, `ble.spoofer`, `ble.sour_apple`,
  `ble.airtag_spoof`, `ble.skimmer`(主动扫描会发 probe request), `nrf.proto_kill`,
  `ble.jammer`, `nrf.mousejack_inject`, `nrf.esb_replay replay` 的功能闭环,
  `wifi.beacon_spam`, `wifi.deauth`, `wifi.probe_flood`, `wifi.hidden_ssid`,
  `wifi.wps_scan`, `wifi.arp_scan`, `wifi.captive_portal`, `wifi.karma`。
- `wifi.arp_scan` 的 STA 连接 + lwIP ARP 扫描未连接真实 AP 验证。
- `wifi.captive_portal`/`wifi.karma` 未用手机浏览器验证 DNS 劫持/表单提交/凭据捕获;
  凭据导出到 SD 未实现(仅 RAM 状态计数)。
- WPS 扫描未上机(未运行主动 WiFi 扫描)。
- 手机/Android/Watch BLE 控制台未在本 `03fd9bc` 上复测;控制通道回归沿用
  `2026-12-13` 证据,不能替代本轮上机。
- `ble.ducky`、`rfid.*`、`gps.*`、`tools.serial/firmware_update/touch_calib` 仍为
  LEGACY(范围外)。
