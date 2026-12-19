# RF-Lab 执行交接(2026-12-19,主路线:Flipper Zero 移植)

> **用途**:另起会话时先读这一页,再按链接读方案与计划。
> **状态、测试债务、优先级只以 [`02-plan.md`](02-plan.md) §5.10 为准**;本页只留路线状态、
> 锁定决策、当前队列、启动提示和禁止事项。
> 仓库 `/home/myf/DSH/Dev/rf-lab`(master 主工作树)
> · 主路线 worktree `/home/myf/DSH/Dev/rf-lab/rf-lab-div-flipper`(`hw/esp32div-flipper`)
> · 归档说明 [`archive/README.md`](archive/README.md)

## 0. 一句话

**主路线 = Flipper Zero 固件全量移植到 ESP32-DIV V2**:M0/M1/M2 已上机,M3 进行中;
先收尾 M2(XPT2046 触摸、长按 Back、蜂鸣器/WS2812、30 min soak),再推进 M3
(Sub-GHz 剩余功能、IR、NRF24 #1、BLE、WiFi、heap soak)与 M4 外设。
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
| 产物/备份 | `~/DSH/Dev/rf-lab/div-flipper-artifacts/`、`~/DSH/Dev/rf-lab/div-backups/` | 当前固件 `furi_esp32.bin` 2,611,904 B,sha256 `3e47e475…6d37`(SD 20 MHz);已含 RMT TX 修复 |
| 归档路线 | `master`(C3 固定码主线 + Web/Android/Watch/uConsole/官网)、`hw/esp32div`(DIV Arduino/Web LEGACY) | 保留代码/证据/回滚;不再推进,见 [`archive/README.md`](archive/README.md) |

## 2. 当前队列(主路线,详见 `02-plan.md` §5.10)

| 顺序 | 任务 | 通过标准 |
|---|---|---|
| 1 | M2 收尾:XPT2046 触摸校准/手势(轴映射/阈值)、长按 SELECT=Back 手感、PCF 五键回归 | 实物操作逐项证据;与屏幕方向一致 |
| 2 | M2 收尾:蜂鸣器/WS2812 实测;桌面/设置/文件浏览器/SubGHz 连续 30 min soak + heap 最低水位 | 30 min 无 panic/OOM;记录 heap 水位 |
| 3 | M3:Sub-GHz 剩余功能(其它协议族/Playlist/Jammer/Bruteforce、Read RAW 433.92、RF Spectrum 无 PSRAM 方案或菜单隐藏)与 C3 互测 | 每项 Device 证据;已知 315/433.92 Princeton/Read/RAW/Analyzer 已过 |
| 4 | M3:IR 学习/通用库、NRF24 #1 空口、BLE 主机配对/串口、WiFi(无 PSRAM 裁剪) | 各自上机/对端证据;heap 水位记录 |
| 5 | M4:XPT2046(如未在 M2 完成)、PN532/ST25R3916、I²S DAC、iButton、RDM6300 | 单独上机证据;未接模块不画假 UI |
| 6 | GPL-3.0 / 第三方 Notice 清理与公开分发门禁;全量回归 | 公开分发前满足 GPL-3.0 与 RF24 × arduinoFFT 冲突处理 |

**不要**在本页维护状态:版本、测试计数、已关闭项都写在 [`02-plan.md`](02-plan.md) §5.10。

## 3. 新会话启动提示(可直接粘贴)

```text
仓库:/home/myf/DSH/Dev/rf-lab(主路线 worktree:rf-lab-div-flipper,分支 hw/esp32div-flipper)
先按顺序读:AGENTS.md → docs/09-ref-flipper-port.md → docs/02-plan.md §5.10 → firmware-flipper/README.md。
主路线 = Flipper Zero 固件全量移植到 ESP32-DIV V2;其他路线已归档(docs/archive/README.md),不主动推进。
设备:ESP32-DIV V2,双 USB-C(/dev/ttyUSB0 控制台;原生 USB RPC 用 div_rpc.py --serial 80:45:6B:43:C1:E4)。
当前固件 3e47e475…(2,611,904 B,SD 20 MHz);Sub-GHz Princeton 315/433.92 已与 C3 双向互测通过。
下一步:M2 收尾(XPT2046 触摸/长按 Back/蜂鸣器/WS2812/30 min soak)→ M3(IR/NRF24/BLE/WiFi/剩余 Sub-GHz)。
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
