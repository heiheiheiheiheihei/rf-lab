# div.54 — RAM 优化 B 组(LEGACY 大数组改按需分配)

日期: 2026-12-19
分支: `hw/esp32div`
固件: `0.8.0-div.54`
提交: `6976a88`
板卡: ESP32-DIV V2.0 (ESP32-S3-WROOM-1U-N16, 16 MB Flash, 无 PSRAM)

## Build

```bash
~/.platformio/penv/bin/pio run -d firmware-div -e div
python3 firmware-div/scripts/check_size.py
sha256sum firmware-div/.pio/build/div/firmware.bin
```

| 指标 | div.53 (`15ee6dc`) | div.54 (`6976a88`) | 变化 |
|---|---:|---:|---:|
| 链接 RAM | 163,128 B / 327,680 = **49.8%** | 143,280 B / 327,680 = **43.7%** | **-19,848 B** |
| Flash (app 槽) | 2,028,493 B / 3,342,336 = 60.7% | 2,029,413 B / 3,342,336 = 60.7% | +920 B |
| `check_size.py` app | 2,028,864 B | 2,029,776 B | +912 B |
| `firmware.bin` sha256 | — | `c6e45e34ac47630ecd23d398a6a287881c939c16527eab4b1486c9c36db8d6cc` | — |

设备 `hello`: `{"fw":"0.8.0-div.54","build":"6976a88"}`。
最终 `nm -S` 确认以下符号已是 4 字节指针(不再是数组):
`PacketMonitor::vReal/vImag`, `replayat::vRealSUB/vImagSUB`,
`WpsScanner::s_aps`, `HiddenSsidReveal::s_aps`, `ArpScanner::s_aps/s_hosts`,
`KarmaAttack::s_list`, `BleSniffer::sniffer`。

## 改动

| LEGACY 对象 | 原静态 RAM | 现行为 |
|---|---:|---|
| `PacketMonitor` FFT `vReal/vImag` | 4,096 B | `ptmSetup` 分配；`ptmLoop` 两个退出路径释放 |
| `replayat` FFT `vRealSUB/vImagSUB` | 4,096 B | `ReplayAttackSetup` 分配；`ReplayAttackLoop` 顶部/循环末尾检测退出并释放 |
| `WpsScanner::s_aps` | 2,304 B | setup 分配，teardown 释放 |
| `HiddenSsidReveal::s_aps` | 1,920 B | setup 分配，teardown 释放 |
| `ArpScanner::s_aps` + `s_hosts` | 2,688 B | setup 分配，teardown 释放 |
| `KarmaAttack::s_list` | 1,408 B | setup 分配；teardown 在 `s_mux` 下置空后释放；回调解引用前检查空指针 |
| `BleSniffer` 单例对象 | 3,376 B | `new (std::nothrow)` 在 setup 创建，`exit()` 先 stop/release 回调再 delete |
| 合计 | **19,888 B**(符号对齐后实测链接 RAM -19,848 B) | 未使用 LEGACY 时不占静态 RAM |

**Key Judgment**: 这些数组只被旧 TFT 菜单的 `while()` 功能使用，不应随 BLE/WiFi/新服务常驻。
**Avoided Misfix**: 不把事件环 32、Sub-GHz 4096 边沿、BLE `s_txRing` 一起砍掉；不动 UI 字体/图标(在 Flash)；不把数组简单改成常驻 heap 冒充总 RAM 下降。

## 运行时 heap

| 场景 | div.53 | div.54 | 变化 |
|---|---:|---:|---:|
| BLE-only 启动后 | 95,524 B | **115,372 B** | +19,848 B |
| Portal 启动时 | 39,128 B(上一次实测) | **58,976 B** | +约 19.8 KB |
| Portal 停止后 BLE 仍可连 | 是 | 是 | 服务回归通过 |

## Host

```bash
./firmware-div/tools/div_host_test.sh
python3 firmware-div/tools/div_contract_test.py
```

- host tests: **PASS**
- contract: **PASS**, `49 tools / legacy=14 / desc=23656 B`

## Device — 服务回归(最终构建 `6976a88`)

- 启动 `BLE INFO`: `heap=115372`, BLE 控制台 `adv=1`。
- C3 临时 GATT client: `BLECONN OK mtu=255`, hello/auth 正常;`get tools page=3 page_size=12`
  15 条通知全部合法 JSON，最大行 598 B。
- Portal: C3 `STA FreeWiFi` → `ip=192.168.4.10`，HTTP `200 OK` + `<h3>Connected</h3>`，
  DNS A `192.168.4.1`，DIV done `clients=1 creds=1`;`[svc] portal up ... heap=58976`。
- C3 已恢复原固件 `0.7.2 build=68b2bf5` + NVS 备份;`sta=Mark`,codebook 29 条。

## Device — LEGACY 画面(部分验证)

旧 TFT 菜单是 one-way handoff 且功能在主循环内阻塞；本轮用**临时**串口按钮注入
(验证后已从最终代码移除)进入/退出旧功能页，主要确认新分配/释放路径不崩溃：

| LEGACY 功能 | 结果 |
|---|---|
| `PacketMonitor` | 成功进入，串口输出 `[PCAP] PacketMonitor: SD/PCAP logging not started`；退出后 WiFi 驱动常驻使 heap 降低(与已有 WiFi 行为一致)，未崩溃 |
| `BleSniffer` | 两次进入并退出；退出后 heap 111,440 → 111,980(稳定，未出现每次 3.4 KB 累积泄漏) |
| `ReplayAttack` | 成功进入并退出一次，未崩溃(退出后 heap 受 WiFi/BLE 栈状态影响，未做同状态二次对比) |
| `WPS Scanner` / `Hidden SSID` / `ARP Scanner` / `Karma Attack` | 代码分配/释放路径已审计并编译通过；**未完成旧菜单下逐个功能真机回归** |

## Unverified / 未做

- **WPS/Hidden/ARP/Karma/Replay 旧菜单功能未逐个完成真机功能回归**：旧菜单 one-way 且功能
  `while()` 阻塞，本轮临时按钮注入仅覆盖上表；最终代码已移除注入 hook。需要物理按键/触摸或
  重新加 bench hook 才能完成其余旧画面回归。
- `PacketMonitor`/`ReplayAttack` 的 FFT 数组释放通过代码路径与退出路径验证，但退出后 heap
  读数受 WiFi 驱动常驻/其他栈状态影响，未用同状态二次进入做精确 -4 KB 对比。
- 未处理 WiFi 工具结束后的 WiFi 驱动常驻(~60 KB heap);见 div.52 证据。
- 事件环 32、Sub-GHz `s_edgeUs` 4096、BLE `s_txRing` 8 KB 保持不变。
- 本轮未上手机/Android/Watch 真机复测。
