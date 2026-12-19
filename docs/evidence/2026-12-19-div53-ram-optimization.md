# div.53 — 静态 RAM 优化 A 组(OTA 行缓冲按需分配 + BLE 输出缓冲 2 KB)

日期: 2026-12-19
分支: `hw/esp32div`
固件: `0.8.0-div.53`
提交: `15ee6dc`
板卡: ESP32-DIV V2.0 (ESP32-S3-WROOM-1U-N16, 16 MB Flash, 无 PSRAM)

## Build

```bash
~/.platformio/penv/bin/pio run -d firmware-div -e div
python3 firmware-div/scripts/check_size.py
sha256sum firmware-div/.pio/build/div/firmware.bin
```

| 指标 | div.52 (`48a00fb`) | div.53 (`15ee6dc`) | 变化 |
|---|---:|---:|---:|
| 链接 RAM | 172,848 B / 327,680 = **52.7%** | 163,128 B / 327,680 = **49.8%** | **-9,720 B** |
| Flash (app 槽) | 2,028,141 B / 3,342,336 = 60.7% | 2,028,493 B / 3,342,336 = 60.7% | +352 B |
| `check_size.py` app | 2,028,512 B | 2,028,864 B | +352 B |
| `firmware.bin` sha256 | `7f3d38e9...` | `68c941825f8ef1a313ad1b484a7a7db1ba830676707b1a52073e7e77996cce2d` | — |

设备 `hello`: `{"fw":"0.8.0-div.53","build":"15ee6dc"}`。

## 改动

### A1. 串口行缓冲

- 原来 `divdebug::s_line[8192]` 常驻，只因为 OTA 的 base64 行(4 KiB chunk → ~5.5 KB base64)
  需要长行；普通串口命令远小于 512 B。
- 现在常驻 `s_line[513]`(契约 `line_max=512`)；`s_otaLine` 仅在
  `divota::active()` 为真时 `malloc(8192)`，`OTA ABORT`/会话结束后释放。
- 超出当前缓冲区的行现在整行丢弃并打印 `[console] line too long`，
  不再把截断后的内容交给 `handle()` 执行。

### A2. BLE JSON 输出暂存

- `divble::s_out` 4096 → **2048 B**。
- 依据: 契约要求单个 tool descriptor ≤900 B；最终构建 BLE 查询 page 3
  (12 个 tool) 最大完整 JSON 行 595 B；`state` 595 B；`ack` 139 B。
  事件环仍为 32 条、每条事件仍按原字段输出，未削减事件容量。

## Key Judgment / Avoided Misfix

- **根因**: 常驻 RAM 里有两块“按最坏情况分配”的缓冲：8 KB 串口行(实际只有 OTA 用)
  和 4 KB BLE 输出(实际最大行 ~0.9 KB)。
- **Key Judgment**: 只把 OTA 专用缓冲移出静态 RAM；契约要求的事件环 32 条、
  Sub-GHz 4096 边沿容量保持不变。
- **Avoided Misfix**: 不把事件环降到 16(违反 `limits.event_ring=32` 最低契约)，
  不压缩 `s_edgeUs` 4096(会改变 Sub-GHz 捕获容量)，也不把全部缓冲改 heap
  冒充“总 RAM 减少”(物理总量不变，只是静态变 heap)。

## 运行时 heap 实测

| 场景 | div.52 | div.53 | 说明 |
|---|---:|---:|---|
| BLE-only 启动后 | 85,804 B | **95,524 B** | +9,720 B |
| `wifi.captive_portal` 启动时 | 29,288 B | **39,128 B**(另一次 38,592) | +约 9.3–9.8 KB |
| portal 停止后 WiFi idle | 26,320 B | **40,520 B** | 旧值 26,320 为 div.52 测试后;非同一时刻对比 |
| OTA BEGIN(1024 B 测试镜像) | — | 40,520 → **32,248 B** | 长行缓冲 + OTA 状态占用 |
| OTA ABORT 后 | — | **40,524 B** | 8 KB 行缓冲已释放，恢复至约原值 |

说明: 优化不改变物理 512 KB SRAM 总量；静态 BSS 释放的 9,720 B 变成运行时 heap 余量。

## Host

```bash
./firmware-div/tools/div_host_test.sh
python3 firmware-div/tools/div_contract_test.py
```

- host tests: **PASS**
- contract: **PASS**, `49 tools / legacy=14 / desc=23656 B`

## Device — 串口 / OTA

- 常规串口: `UI PING → UI PONG`, `SERIAL JSON` 可用，JSON ack 正常。
- 超长行: 发送 600 个 `X` → `[console] line too long`；随后 `UI PING` 仍正常。
- **新 OTA 路径**（运行时 8 KB 行缓冲）:
  - 优化构建上执行 `div_serial_ota.py`，两次均 `[ota] verify ok`，时间 69.4 s / 69.5 s。
  - 最终干净构建 `15ee6dc` 经 OTA 刷入: `[ota] verify ok slot=app0`，69.7 s。
  - 4 KiB chunk base64 行完整传输，没有截断。
- 空会话内存回收: `OTA BEGIN 1024 <sha>` 后 heap 40,520 → 32,248 B；
  `OTA ABORT` 后 40,524 B。

## Device — BLE 控制信道 / 输出

C3 临时测试固件作为 NimBLE GATT client；验证后 C3 恢复原固件 + NVS。

- `BLE CONNECT` → `BLECONN OK mtu=255`；收到 `hello`、`auth ok=1`。
- `get tools page=3 page_size=12` → 15 条通知行全部为合法 JSON，12 个 tool，
  最大行 **595 B**；`ack` 行 139 B；`code=8 why=arm` 门控 ack 正常。
- 优化构建上查询全部 5 页(49 个 tool)收集到 49 条 tool 行，观察到最大 tool 行 891 B
  (仍 < 2048 B；一次串口读取边界造成的拼接伪影未计入 JSON 解析)。
- portal 停止后 BLE 控制信道仍可连接、获取 tools。

## Device — Portal 回归

- 优化构建 / 最终干净构建均用 C3 临时 STA 验证：
  - C3 `STA FreeWiFi` → `ip=192.168.4.10`，`WEVT 4` + `WEVT 7`
  - `HTTP 192.168.4.1 80 /login alice s3cret` → `HTTP/1.1 200 OK` + `<h3>Connected</h3>`
  - `DNS 192.168.4.1 test.local` → `RESP len=44 ancount=1` + `DNS A 192.168.4.1`
  - DIV done: `OK captive_portal clients=1 creds=1`
- 静态 RAM 减少后 portal 启动 heap 从约 29.3 KB 升到约 39 KB，功能不回归。

## 对端恢复

- C3 原固件 `0.7.2 build=68b2bf5` 写回 `0x20000`，NVS 备份 `/tmp/c3_nvs.bin`
  写回 `0x9000`。
- 恢复后 `INFO`: `sta=Mark sta_ip=192.168.5.159`, `codebook count=29/64`。
- DIV 最终运行 `0.8.0-div.53 build=15ee6dc`。

## Unverified / 未做

- 本次只做 A 组(静态 RAM 削减)，**B 组** legacy 大数组(WPS/Hidden/ARP/Karma/FFT/
  BleSniffer 约 19 KB)未动；需要逐个回归 LEGACY 功能。
- 未处理 WiFi 工具结束后 WiFi 驱动常驻约 60 KB heap 的问题(`esp_wifi_deinit`
  与 BLE 共存超时)；这是运行时 heap 的下一项大课题。
- 未降低 `s_txRing`(8 KB，12-tool 分页需要)、事件环 32、`s_edgeUs` 4096。
- OTA 单行 8 KB 上限未变：4 KiB chunk(默认)支持；更大的 chunk 不支持。
- 本轮未上手机/Android/Watch 真机复测。
