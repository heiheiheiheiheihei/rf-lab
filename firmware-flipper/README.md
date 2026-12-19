# firmware-flipper — Flipper Zero 固件移植到 ESP32-DIV V2(起步阶段)

状态:**M1 上机 bring-up 进行中(2026-12-19)**:已完成整片备份、16 MB 双 OTA 重分区、
烧录与启动;BLE 广播 / SD 1 MHz 挂载 / 串口 SD 上传已实测;UI 目视、按键/触摸与射频外设仍待验。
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
| `apply.sh` | 把 `overlay/` + `patches/0001-esp32div-board.patch` 应用到沙箱 |
| `build_div.sh` | 检查 IDF v5.4.1 → fetch/apply → `idf.py -B <build_dir> -DFLIPPER_BOARD=esp32div ... build` → 校验产物与 app 槽上限并打印 sha256 |
| `flash_div.py` | 备份/校验/恢复/全量烧录工具:先 16 MiB 备份+sha256,再写 bootloader/分区表/app 并擦 otadata;`tests/test_flash_div.py` 为主机测试 |
| `upload_sd.py` | 主机端串口 SD 上传工具(CP2102 UART0,触发 `SDUP`,460800 8N1,raw-DEFLATE 4 KiB 块,CRC16 帧 + ACK/NACK;可按 zip 前缀/排除项/断点跳过) |
| `overlay/sdkconfig.defaults.esp32div` | 16 MB Flash、双 OTA 16 MB 分区表、无 PSRAM、UART0 控制台、收紧 WiFi/LWIP |
| `overlay/components/furi_hal/boards/board_esp32div.h` | DIV V2 引脚/能力表(ILI9341/PCF8574/CC1101/SD/IR/NRF24 #1/WS2812) |
| `overlay/components/furi_hal/esp_lcd_panel_ili9341.{c,h}` | ILI9341 面板驱动(IDF `esp_lcd` 无内置 ILI9341) |
| `overlay/targets/esp32div/target_input.c` | PCF8574 五键输入(长按 SELECT = Back)+ XPT2046 手势触摸(滑动=方向键、点击=OK、长按=Back;原始轴映射待上机校准) |
| `overlay/components/furi_hal/esp32div_sd_upload.{c,h}` | DIV 专用串口 SD 文件接收任务(补偿无原生 USB OTG);开发/bring-up 工具,任务名 `SdUpload` |
| `patches/0001-esp32div-board.patch` | 显示/SPI/蜂鸣器/构建脚本/`fam_config.py`(无 PSRAM 板排除 `wlan`+`streaming`)/wifi HAL 弱桩/`main/app_main.c` 启动上传任务的改动 |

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
  --out ~/DSH/Dev/div-backups/div-v2-factory.bin
python3 <repo>/firmware-flipper/flash_div.py flash-full --port /dev/ttyUSB0 \
  --bootloader build_esp32div/bootloader/bootloader.bin \
  --partition-table build_esp32div/partition_table/partition-table.bin \
  --app build_esp32div/furi_esp32.bin \
  --backup ~/DSH/Dev/div-backups/div-v2-factory.bin --dry-run
# 去掉 --dry-run 才写
```

**上机前必须整片备份原片**并验证可回滚(`flash_div.py backup --verify_flash` 已实测;
DIV 分支 R1 的 `firmware-div/scripts/div_backup.py` 是另一条备份流程)。再写全量:
bootloader @0x0、partition-table @0x8000、app @0x10000(先擦 otadata 或写 `ota_data_initial.bin`)。
现有 DIV 8 MB 表 app 槽 0x330000 装不下 Flipper32 镜像,必须换
`partitions_ota_16mb.csv`。NVS 仍在 0x9000。

## 当前覆盖 / 未完成(2026-12-19 上机后)

- **Build PASS**:ESP-IDF v5.4.1 完整构建/链接;`furi_esp32.bin` **2,611,376 B**
  (sha256 `f767dcbd…012b`,41% / 0x5F0000 槽)。静态 RAM:`.dram0.bss` 67,448 B、
  `.dram0.data` 27,332 B、`.iram0.text` 96,667 B;`heap_init` 可用 **217+21+32+7 KiB**。
- **无 PSRAM 内存修复**:`fam_config.py` 对 `esp32div` 排除 PSRAM 专用 `wlan`(WiFi/Marauder)
  与 `streaming`(DLNA/AirPlay/Cast)应用(约 130 KB 静态 DRAM);`components/wifi/wlan_hal.c`
  加 `wlan_hal_evil_portal_is_running()` 弱桩。启动后**空闲 heap ≈54–63 KiB、
  maxblock ≥31,744 B**(含上传任务 8 KB UART 环形缓冲;会话缓冲按需分配/释放)。
- **已上机(串口日志实测)**:
  - 原片整片备份 `/home/myf/DSH/Dev/div-backups/div-v2-factory-2026-12-19.bin`
    (16 MiB + `.sha256` + `verify_flash` OK);写入 bootloader `0x0` / 16 MB 双 OTA 表 `0x8000`
    / app `0x10000` / otadata `0xBF0000`,NVS `0x9000` 未擦;之后 app 可单独重烧 `0x10000`。
  - 启动到 `All services started, entering background...`(约 3.0 s);期间**无 panic**。
  - ILI9341 初始化成功:`Display initialized (128x64, scaled 312x156, stripe=8 lines, buf=5120 bytes)`。
  - PCF8574 按键初始化成功:`PCF8574 @0x20 initialized`(I²C0 复用电源服务已装总线)。
  - SD 1 MHz 挂载成功:`SD clock requested=1000 kHz actual=1000 kHz`,`card mounted`(SC16G)。
  - BLE 启动成功:`BLE profile started`、`BLE App started OK`、`advertising started`、
    `BtSrv ready (enabled=1)`;此前低 RAM 时的 `BLE_INIT: Malloc failed` 与 `/int` 设置保存
    `invalid parameter`(malloc 失败导致)消失。
  - 串口 SD 上传通道实测:**整棵 `sdcard.zip` 3,825 文件 / 29,899,629 B raw 上传完成**
    (`sent=3825 skipped=0`,1,249.1 s ≈ 20.8 min,逐文件 CRC32/size 校验通过);1 MiB 文件约
    22 s(~47 KB/s,受 1 MHz SD 写限制)。921600 连续突发在 1692 B 帧上实测丢 3–6 B,
    改为 460800 并加 NACK 重发;同目录连续文件缓存父目录后小文件 ~0.13 s/个。
  - 上传资产后重启:Desktop 选中 SD 动画 `L1_Painting_128x64`(空卡时为回退
    `L0_NoDb_128x51`),证明 `/ext/dolphin` 资产已可读;空闲 heap 71,140 B / maxblock 31,744 B。
- **主机测试**:`firmware-flipper/tests` 10 tests OK;`flash_div.py flash-full --dry-run` 通过。
- **未验**:屏幕目视(显示内容/方向/颜色/帧率)、PCF 五键与长按 SELECT=Back 手感、
  XPT2046 手势方向/阈值、蜂鸣器/WS2812 实测、SD 资产驱动 UI(dolphin/IR/SubGhz 设置)、
  CC1101 315/433.92 收发、IR、NRF24 #1、BLE 主机配对/串口、Flipper 应用/外部 `.fap` 运行、
  30 min soak、NFC/I²S/iButton/RDM6300(硬件缺口)、GPL/第三方 Notice 全量清理。
  调试留下 `/ext/uptest.bin`(4,096 B 测试片段,可在文件浏览器删除)。
- 详细证据:[`../docs/evidence/2026-12-19-flipper-port-m1-bringup.md`](../docs/evidence/2026-12-19-flipper-port-m1-bringup.md)。

## 许可

overlay/patch 与 Flipper32 上游一起构成 GPL-3.0 衍生作品;`hw/esp32div` 分支
2026-12-19 已批准在分支内直接复用 GPL-3.0,公开分发前需整分支满足 GPL-3.0 义务
(并解决 `firmware-div` 既有的 RF24 × arduinoFFT 冲突)。`master` C3 主线不引入。

## M1 上机操作单(需要硬件在场)

产物与 SD 资产已放仓库外 `~/DSH/Dev/div-flipper-artifacts/`:
`furi_esp32.bin`(2,611,376 B,sha256 `f767dcbd…012b`)、`bootloader.bin`、
`partition-table.bin`、`ota_data_initial.bin`、`sdcard.zip`(v2.3.5)与 `SHA256SUMS`。

1. **确认串口**:`ls -l /dev/ttyUSB*`(DIV 是 CP2102,通常 `/dev/ttyUSB0`);同一时间只开一个句柄。
2. **整片备份原厂 16 MiB(必须先做)**:
   ```bash
   python3 firmware-flipper/flash_div.py backup --port /dev/ttyUSB0 \
     --out ~/DSH/Dev/div-backups/div-v2-factory-$(date +%F).bin
   # 产出 .bin + .sha256;脚本会再跑 verify_flash
   ```
3. **dry-run 全量烧录**(确认闸门与命令):
   ```bash
   python3 firmware-flipper/flash_div.py flash-full --port /dev/ttyUSB0 \
     --bootloader ~/DSH/Dev/div-flipper-artifacts/bootloader.bin \
     --partition-table ~/DSH/Dev/div-flipper-artifacts/partition-table.bin \
     --app ~/DSH/Dev/div-flipper-artifacts/furi_esp32.bin \
     --backup ~/DSH/Dev/div-backups/div-v2-factory-YYYY-MM-DD.bin --dry-run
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
   - SD 1 MHz 挂载、`/ext` 资产;蜂鸣器/WS2812;Sub-GHz/IR/BLE。
7. **回滚原厂固件**:
   ```bash
   python3 firmware-flipper/flash_div.py restore --port /dev/ttyUSB0 \
     ~/DSH/Dev/div-backups/div-v2-factory-YYYY-MM-DD.bin
   ```
8. 上机结果写新文件 `docs/evidence/YYYY-MM-DD-*.md`(失败也写),不要改旧证据。
