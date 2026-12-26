# RF-Lab 执行交接(2026-12-19,主路线:Flipper Zero 移植)

> **用途**:另起会话时先读这一页,再按链接读方案与计划。
> **状态、测试债务、优先级只以 [`02-plan.md`](02-plan.md) §5.10 为准**;本页只留路线状态、
> 锁定决策、当前队列、启动提示和禁止事项。
> 仓库 `/home/myf/DSH/Dev/rf-lab`(master 主工作树)
> · 主路线 worktree `/home/myf/DSH/Dev/rf-lab/rf-lab-div-flipper`(`hw/esp32div-flipper`)
> · 归档说明 [`archive/README.md`](archive/README.md)

## 0. 一句话

**主路线 = Flipper Zero 固件全量移植到 ESP32-DIV V2**:M0/M1/M2 已上机,M3 进行中;
2026-12-19 拍板:**暂时不外接模块**(缺失硬件应用从菜单移除);2026-12-20 已完成
P0 自动项(范围裁剪/内存预检/loader 菜单释放/RF Spectrum 内部 RAM/NRF24 去选通/
21 应用扫测/JS Runner 退出 UAF 修复/80 轮 JS 专项+终版 30 min soak+heap/能力矩阵初稿,
P0 终版固件 `4fb52f2c…f458`)与 **round 2**(终版固件 `9296fd23…21eb`,3,007,904 B):
无 PSRAM `wlan` 裁剪+真实 STA 扫描(14 AP,3 轮无泄漏)、NRF24 #2↔#3 空口 20/20、BruteForce
PT2262 433M 发射被 C3 收到 8 帧、USB-Storage 主机只读挂载、BadUSB HID 键盘报告捕获、U2F
`0483:5741` 枚举+INIT/PING;以及 **round 3**(终版固件 `86a01555…ced4`,3,007,744 B):
用 C3 做 BLE/WiFi 对端验证 BLE Walk 扫描并连接 C3 GATT(3 services,MTU 200)、BLE Spam
Apple Device Popup 空口被 C3 临时扫描器捕获(172 包/164 条/27 device ID)、Flipper BLE 串口
广播 `Flipper Spark` UUID 0x3080 被捕获、`wlan` STA 连接 C3 AP(WPA2,IP 192.168.4.2);
修复 no-PSRAM BLE 启动 OOM 崩溃(延迟视图/跳 SD UUID/64 KiB 预检)与 controller `INITED` deinit
~30 KiB 泄漏(同一启动 2 轮 Spam+Walk 退出 free 82,988 B 稳定);以及 **round 4**(终版固件
`b8f8dff4…09c7`,3,007,088 B):BLE HID(BadUSB BLE→C3 ESP-HID,自定义 `DIV-HID3`,LE SC NC 配对,
15 条 HIDIN 报告;限制:RPC/bridge 活跃时堆不足配对超时,需关 RPC)、BLE Spam 10 攻击被 C3
NimBLE 扫描器捕获、WiFi SSID Spam(C3 149 假 SSID/402 beacon)、定向 Deauth(DIV 1942 帧,
C3 963+961)、Evil Portal(DHCP 192.168.4.2、DNS hijack、GET 3,843 B、POST 捕获并回 3,814 B;
修 no-PSRAM DNS cache/RTCRAM 栈/raw-socket HTTP,解决 DMA 堆耗尽导致 DHCP/TCP 无响应);
待现场确认 XPT2046/长按 Back/蜂鸣器/WS2812 与 IR 空口/BLE 手机/PC 配对与串口数据/BLE Spam
其它场景/WiFi 其它攻击/WebFS/OTA/Sub-GHz 其它协议/TPMS/多键/Jammer 实效等。
**2026-12-20 round 5 WIP(进度存档)**:设备当前运行 2026-12-26 镜像 `9deb7657…4af4`;3 处候选修复(RACE UUID 0x61、Handshake 信道在 promiscuous 后重设+日志、Smart Deauth no-PSRAM 内存/启动顺序)已随该镜像烧录,Smart Deauth scan 真机通过无 OOM,RACE/Handshake 仍待 C3 对端复测。此前已验证 BLE Walk/Auto Walk/Tracker 5 类/ARP 网络扫描/端口扫描;待继续 WebFS(raw HTTP)/Evil Portal Router verify/Karma/Bridge/option114/OTA/Deauth All/SAE Flood/STA 回退。证据见 [`evidence/2026-12-20-flipper-round5-wip.md`](evidence/2026-12-20-flipper-round5-wip.md);探针在 `~/DSH/Dev/rf-lab/div-flipper-artifacts/c3-probes-2026-12-20/`,C3 备份在 `~/DSH/Dev/rf-lab/div-backups/c3-pre-round5-2026-12-20.bin`。**2026-12-26**:中文显示层(0002)与板载硬件反馈 H1–H4(4 颗 WS2812 链/蜂鸣器/屏幕 RSSI 条/设置持久化)已构建并烧录到 DIV,终版镜像 `3,051,264 B` sha256 `9deb7657…4af4`(host 26 tests OK);真机已确认设置中文/持久化、NRF24 自检 LED+蜂鸣器、Off 静音/熄灭、4 颗红灯/信号条/环境灯回红、BLE/WiFi/Sub-GHz 截屏与 Smart Deauth scan 无 OOM;C3 尚未接入,30 min soak 未跑;证据 [`evidence/2026-12-26-flipper-hardware-feedback.md`](evidence/2026-12-26-flipper-hardware-feedback.md)。

**其他路线(C3 固定码主线、DIV Arduino/Web `hw/esp32div`)暂时归档**,不新增功能/不发版。

## 1. 主路线已锁定决策

| 决策 | 锁定值 | 后果 / 证据 |
|---|---|---|
| 上游基座 | `Bacondude117/Flipper32@e420310605410aa951ab03d65a410cc7aedb7277`(GPL-3.0) | overlay + patch 不整包 vendored;见 [`09-ref-flipper-port.md`](09-ref-flipper-port.md) |
| 目标板 | ESP32-DIV V2(`esp32div`,ESP32-S3-WROOM-1U-N16,无 PSRAM,16 MB Flash) | `BOARD_ANIMATION_FRAME_RAM_BUDGET 4096`、BLE 默认关;重应用受限 |
| 显示/输入 | ILI9341 横屏、**天线在左** = MADCTL `0xE8`(320×240);PCF8574 五键按 90° 逻辑重映射;长按 SELECT=Back | 实物已确认(2026-12-19);XPT2046 轴映射待校准 |
| 休眠/背光 | 休眠清黑 GRAM(不发 DISPOFF/SLPIN),暂停 commit/draw,唤醒重绘 | V2 背光 LEDK 有 R34 10R 旁路,无法完全关断;实物已确认 |
| SD | IDF SDSPI,**20 MHz**(`BOARD_SD_SPI_FREQ_KHZ 20000`) | SC16G 实测稳定,RPC 大文件读 56→~115 KiB/s |
| 控制/调试 | 原生 USB(USJ `303a:1001` → 发 `qflipper\n` → composite `0483:5740`)+ `div_rpc.py`;UART0 `/dev/ttyUSB0` 控制台/`SDUP` | 多板时 `--serial 80:45:6B:43:C1:E4`;主机测试 16 OK |
| 固件构建 | ESP-IDF v5.4.1;沙箱 `/tmp/fzres/f32/f32` + `firmware-flipper/overlay` + `patches/0001-esp32div-board.patch` | 改 overlay/patch 后跑 `apply.sh` + 构建 + host tests + 新证据 |
| 产物/备份 | `~/DSH/Dev/rf-lab/div-flipper-artifacts/`、`~/DSH/Dev/rf-lab/div-backups/` | 当前固件 `furi_esp32.bin` 3,007,088 B / `0x2DE270`,sha256 `b8f8dff457981bc478f40166079dfd2d9a34e0b9f0102dec46d926826ad209c7`(2026-12-20 round 4;SHA256SUMS 已更新;上一版 round 3 `86a01555…ced4`,3,007,744 B;round 2 `9296fd23…21eb`,3,007,904 B;P0 `4fb52f2c…f458`) |
| 外设范围(2026-12-19) | **暂不外接模块**:无 NFC/125 kHz/iButton/I2S/第二按键/电池检测 | 无硬件应用从菜单移除;不保留假入口/假按钮 |
| 归档路线 | `master`(C3 固定码主线 + Web/Android/Watch/uConsole/官网)、`hw/esp32div`(DIV Arduino/Web LEGACY) | 保留代码/证据/回滚;不再推进,见 [`archive/README.md`](archive/README.md) |

## 2. 当前队列(主路线,详见 `02-plan.md` §5.10)

| 顺序 | 任务 | 通过标准 |
|---|---|---|
| 1 | 下一批人工在场项:XPT2046 触摸校准/手势、长按 SELECT=Back 手感、PCF 五键/屏幕方向回归、蜂鸣器/WS2812、RF Spectrum 彩色画面目视 | 操作者现场确认证据 |
| 2 | P0 自动项(已完成 2026-12-20):无电池/死 wlan 入口裁剪;loader 菜单释放~24KB;OOM 预检+弹窗;BLE 关栈释放;21 应用扫测;首轮 30 min soak 发现并修复 JS Runner 退出视图 UAF;80 轮 JS 专项+终版 30 min soak+heap;能力矩阵初稿 | 见 `docs/evidence/2026-12-20-flipper-p0-scope-memory.md`、`2026-12-20-flipper-p0-soak30.md`、`2026-12-20-flipper-capability-matrix.md`(待操作者确认矩阵) |
| 3 | P1 剩余:Sub-GHz 其它协议/TPMS/多键/Jammer 实效;IR 空口;BLE 手机/PC 配对与串口数据交互;BLE Spam Walk/Auto Walk/Tracker/Airoha RACE;`wlan` Smart Deauth/Deauth All/SAE Flood/Handshake/ARP/端口扫描/WebFS/OTA/掉线回退/Evil Portal Router verify 与真机 captive portal;BadUSB 真实桌面注入;U2F REGISTER/AUTHENTICATE;USB-Storage 写入/物理退出(round 2 已完成 wlan 扫描、NRF24 #2↔#3 环路、BruteForce 发射、USB-Storage 只读、BadUSB HID 捕获、U2F INIT/PING;round 3 已完成 BLE Walk 连接 C3 GATT、BLE Spam Apple Popup 空口捕获、Flipper BLE 串口广播捕获、wlan STA 连 C3 AP,并修 BLE OOM 崩溃/泄漏;round 4 已完成 BLE HID(C3 ESP-HID)、BLE Spam 10 攻击空口捕获、SSID Spam、定向 Deauth、Evil Portal 全链路(DHCP/DNS/GET/POST),修 Evil Portal DMA 堆/raw HTTP/RPC 低堆 guard/SDUP lazy ring) | 每项 Device/对端证据;无静默 OOM |
| 4 | P3:更新/回滚、FAP/mJS、资产、72 h 老化、GPL-3.0/Notice/可复现构建 | 发布前满足 GPL 与公开分发门禁 |

**不要**在本页维护状态:版本、测试计数、已关闭项都写在 [`02-plan.md`](02-plan.md) §5.10。

## 3. 新会话启动提示(可直接粘贴)

```text
仓库:/home/myf/DSH/Dev/rf-lab(主路线 worktree:rf-lab-div-flipper,分支 hw/esp32div-flipper)
先按顺序读:AGENTS.md → docs/09-ref-flipper-port.md → docs/02-plan.md §5.10 → firmware-flipper/README.md。
主路线 = Flipper Zero 固件全量移植到 ESP32-DIV V2;其他路线已归档(docs/archive/README.md),不主动推进。
设备:ESP32-DIV V2,双 USB-C(/dev/ttyUSB0 控制台;原生 USB RPC 用 div_rpc.py --serial 80:45:6B:43:C1:E4)。
当前固件 b8f8dff4…09c7(3,007,088 B,2026-12-20 round4:BadUSB BLE HID 经 C3 ESP-HID 验证 15 条 HIDIN 报告需关 RPC 配对;BLE Spam 10 攻击空口捕获;SSID Spam 149 假 SSID/1101 帧;定向 Deauth 1942 帧;Evil Portal 192.168.4.1 DHCP/DNS hijack/GET 3733 B/POST 捕获;修 no-PSRAM Evil Portal DNS cache/RTCRAM 栈/raw HTTP DMA 堆耗尽、RPC 截屏流低堆 guard、SDUP lazy ring;C3 备份恢复 verify OK。round2 30 min soak 通过:1808.3 s/196 轮/392 次启动/49 次菜单检查,0 RPC 失败/0 短截屏/0 日志错误,heap 启动最低 83,032 B/停止最低 78,088 B)。
Round 5 WIP(未构建):见 docs/evidence/2026-12-20-flipper-round5-wip.md;先构建烧录候选修复(RACE UUID/Handshake 信道/Smart Deauth 内存),再复测;C3 备份 div-backups/c3-pre-round5-2026-12-20.bin,探针 div-flipper-artifacts/c3-probes-2026-12-20/。
下一步(需人工/对端):XPT2046 触摸/长按 Back/蜂鸣器/WS2812/RF Spectrum 画面目视;随后 P1 剩余(IR 空口/BLE 手机/PC 配对与串口数据/Ble Spam Walk/Auto Walk/Tracker/Airoha RACE/wlan Smart Deauth/Deauth All/SAE Flood/Handshake/WebFS/OTA/BadUSB 桌面注入/U2F REGISTER 等)。
范围:暂不外接模块;无硬件应用从菜单移除。
不要改 docs/evidence 旧值;Build/Host/Device/Unverified 分别报告;发射频前确认用户在场。
```

## 4. 禁止事项

1. 不要把“构建/主机测试通过”写成“已上机”;没有原始输出的“已确认”不算证据。
2. 不要改 `docs/evidence/` 旧值;新结果写 `docs/evidence/YYYY-MM-DD-*.md`。
3. 不要在无 PSRAM 前提下无视内存预算(动画帧 ≤4 KiB、BLE 默认关、重应用限制先看 heap)。
4. 不要把 Flipper 固件二进制提交进 git;产物放 `~/DSH/Dev/rf-lab/div-flipper-artifacts/`。
5. 公开分发前必须满足 GPL-3.0 / 第三方 Notice;`firmware-div` 保留 LEGACY/回滚,不要删除。
6. 归档路线(C3 固定码 / DIV Arduino/Web / Android/Watch/uConsole/官网)未经用户明确要求不要推进或发版;
   其既有约束保留在 `AGENTS.md` 与历史文档中。
7. 烧录 DIV 按 `firmware-flipper/README.md`:备份→`flash_div.py` 全量/应用写入;NVS `0x9000` 不擦。

## 5. 文档地图

| 文档 | 用途 |
|---|---|
| [`AGENTS.md`](../AGENTS.md) | 唯一入口、路线状态、硬约束、路由、验证命令 |
| [`09-ref-flipper-port.md`](09-ref-flipper-port.md) | **主路线**方案、硬件映射、M0–M5 门禁与风险 |
| [`02-plan.md`](02-plan.md) §5.10 | **主路线**未完成项与优先级(计划单一源) |
| [`../firmware-flipper/README.md`](../firmware-flipper/README.md) | 构建、apply/patch、烧录、RPC 工具、当前覆盖 |
| [`archive/README.md`](archive/README.md) | 归档路线清单与恢复方式 |
| [`00-mvp.md`](00-mvp.md) / [`01-ui.md`](01-ui.md) / [`04-ref-mynova.md`](04-ref-mynova.md) | 归档路线规格/参考(保留) |
| [`05-ref-esp32div.md`](05-ref-esp32div.md) / [`06-div-ui-contract.md`](06-div-ui-contract.md) | 归档 DIV Arduino/Web 方案/契约(保留) |
| [`07-ref-flipper.md`](07-ref-flipper.md) | Flipper Sub-GHz/.sub 参考(历史,归档/参考) |
| [`adr/`](adr/README.md) | 架构决策(历史决策保留) |
| [`evidence/`](evidence/) | 实测事实(只增不改);主路线证据见 `2026-12-19-flipper-*` |
| [`../README.md`](../README.md) | 对外状态摘要(顶部标注主路线/归档) |
