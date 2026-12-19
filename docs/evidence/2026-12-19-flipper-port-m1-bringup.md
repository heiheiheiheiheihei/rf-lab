# 2026-12-19 · Flipper 移植 M1 上机 bring-up(ESP32-DIV V2)

关联:[`../09-ref-flipper-port.md`](../09-ref-flipper-port.md) ·
[`../../firmware-flipper/README.md`](../../firmware-flipper/README.md) ·
[`2026-12-19-flipper-port-m0.md`](2026-12-19-flipper-port-m0.md)

状态:**Build PASS** · **Host PASS(10 tests)** · **Device PARTIAL:已备份/烧录/启动到全部服务,
BLE 广播、SD 1 MHz 挂载、串口 SD 上传已测;UI 目视/按键/触摸与射频外设未验**

## Build

- ESP-IDF **v5.4.1** + `firmware-flipper/build_div.sh`(pin checkout 沙箱);
  工具链 PlatformIO `toolchain-xtensa-esp-elf` 14.2.0,IDF Python 5.5 env,
  `ESP_ROM_ELF_DIR=~/esp-rom-elfs/20240305`。
- 最终镜像:`furi_esp32.bin` **2,611,376 B(0x27D8B0)**,sha256
  `f767dcbd720b70cec427b26bd3d51d56211cb42ecd52bc85adf98cf4dc2a012b`,
  占 `0x5F0000` 槽 41%。`bootloader.bin` 20,848 B sha256 `3c550d5a…1214`;
  `partition-table.bin` 3,072 B sha256 `9170702b…443e`;`ota_data_initial.bin` 8,192 B sha256 `7d2c7ac4…c62f`。
- 静态 RAM(map):`.dram0.bss` 67,448 B、`.dram0.data` 27,332 B、`.iram0.text` 96,667 B
  (对比 M0 未裁剪时 `.dram0.bss` 198,160 B / `.dram0.data` 29,188 B)。
- 无 PSRAM 改动:`fam_config.py` 对 `esp32div` 排除 `wlan`(WiFi/Marauder)与
  `streaming`(DLNA/AirPlay/Cast,静态 DRAM ~130 KB);`components/wifi/wlan_hal.c` 加
  `wlan_hal_evil_portal_is_running()` 弱桩;`BOARD_DISPLAY_STRIPE_HEIGHT=8`(显示 DMA 缓冲
  20 KB→5 KB);`sdkconfig.defaults.esp32div` 收紧 WiFi/LWIP/Bluedroid 表(无 PSRAM 配置)。
- 新增 `overlay/components/furi_hal/esp32div_sd_upload.{c,h}` + `main/app_main.c` 启动
  `SdUpload` 任务 + `upload_sd.py` 主机工具(见 Device)。

## Host

- `python3 -m unittest discover -s firmware-flipper/tests -p 'test_*.py'` → 10 tests OK
  (flash_div 备份/分区表/app 闸门,未改测试语义)。
- `upload_sd.py`:`py_compile` OK;实测 460800 下 README / `subghz/` / `nfc/` /
  `apps/Games/doom.fap` 上传 CRC 与大小校验通过;整棵 `sdcard.zip` 上传结果见下。

## Device(实测)

操作对象仅 `/dev/ttyUSB0`(DIV CP2102,ESP32-S3 MAC `80:45:6b:43:c1:e4`);`/dev/ttyACM0`
为 C3 RF-Lab,未触碰。

1. **整片备份**:`~/DSH/Dev/div-backups/div-v2-factory-2026-12-19.bin`,
   16,777,216 B,sha256 `81ac3a9f8c66970f4a6b09217900dcfcb470857440275c9cc618f82b74a3256d`,
   `.sha256` sidecar + `verify_flash` 通过。
2. **全量烧录**:`flash_div.py flash-full` 写 bootloader `0x0`、16 MB 双 OTA 分区表 `0x8000`、
   app `0x10000`、otadata `0xBF0000`(NVS `0x9000` 未擦);`verify_flash 0x10000` 通过。
   调试期间后续用 esptool 将 app 单独写到 `0x10000` 数次;并两次 `erase_region 0xbf2000 0x20000`
   清 coredump 分区(非 NVS)。
3. **启动(最终 build,115200 串口日志)**:
   - `heap_init`: **217 KiB + 21 KiB + 32 KiB + 7 KiB** 可用
     (`3FCB3048 len 000366C8` / `3FCE9710 len 00005724` / `3FCF0000 len 00008000` / `600FE120 len 00001EC8`)。
   - `FuriHalDisplay: Display initialized (128x64, scaled 312x156, stripe=8 lines, buf=5120 bytes)`。
   - `InputEsp32Div: XPT2046 on SPI1 CS=GPIO18`;`I2C port 0 already installed, reusing`;
     `PCF8574 @0x20 initialized (UP=7 DOWN=5 LEFT=3 RIGHT=4 SELECT=6)`。
   - `FuriHalSd: SD clock: requested=1000 kHz actual=1000 kHz`,`StorageExt: card mounted`(SC16G)。
   - `BLE_INIT: BT controller compile version [d74042a]`、`FuriHalBt: BLE profile started`、
     `BtSrv: BLE App started OK`、`furi_hal_bt_start_advertising ... started=1`、
     `BtSrv ready (enabled=1)`。
   - `Main: All services started, entering background...`(~3.0 s);无 panic / watchdog。
   - `SdUpload: listening on UART0 (trigger 'SDUP' @115200) free=54124 largest=31744`(不同 boot
     空闲 heap 54–63 KiB;会话缓冲在会话结束后释放)。
4. **调试中排除的错误**:
   - 初次烧录 M0 镜像(3,080,736 B,DIRAM 静态 99.19%)在创建 `StorageSrv` 线程栈时
     `xTaskCreateStaticPinnedToCore` assert;用 stripe 8 + 内存裁剪解决。
   - 低 heap 下 BLE `BLE_INIT: Malloc failed`;排除 `wlan`/`streaming` 后 BLE 正常启动。
   - 启动期 `/int` SavedStruct `Open failed ... 'invalid parameter'`:根因是
     `storage_ext_file_open`/`SDFile` malloc 失败导致 `f_open(NULL)` 返回 `FR_INVALID_OBJECT`;
     内存修复后消失。
   - PCF8574 复用电源服务已安装的 I2C0(`i2c_driver_install` 返回 `ESP_FAIL` 时复用)。
   - 串口上传调试:`SdUpload` 作为 service 线程不能返回(返回触发
     `Service threads MUST NOT return` abort);`tinfl_decompressor`(~10 KB)不能放 6 KB 任务栈,
     改堆分配;921600 连续 1692 B 突发实测丢 3–6 B,改 **460800** 并加 NACK/重发。
5. **串口 SD 上传(补偿无原生 USB OTG)**:
   - 协议:`SDUP\n` 触发 → 460800 8N1 → 帧(`A5 5A 42 59` + type + len LE + payload + CRC16);
     `BEGIN`(path+size)→ `DATA`(≤4096 B raw 独立 raw-DEFLATE,ESP32-S3 ROM tinfl 解压)→
     `END`(设备回 CRC32/size 与主机校验);支持 `QUERY` 断点跳过与坏帧 NACK 重发。
   - 实测单个 1 MiB 文件(`apps/Games/doom.fap`,压缩 409,767 B)耗时 22.1 s(约 47 KB/s raw;
     受 1 MHz SD 写入与 stop-and-wait 限制);小文件集 `subghz/`(4 文件 4,683 B)1.5 s、
     `nfc/`(8 文件 57,870 B)2.5 s。
   - **整棵 `sdcard.zip` 上传完成**:3,825 文件 / 29,899,629 B raw,`sent=3825 skipped=0`,
     耗时 **1,249.1 s(≈20.8 min)**,`rc=0`;逐文件 `END` ACK 的 CRC32/size 与主机一致。
     目录缓存(同目录连续文件跳过重复 mkdir,522 次目录切换/3,825 文件)后小文件 ~0.13 s/个;
     1 MiB 文件约 22 s(46–47 KB/s raw,受 1 MHz SD 写与 stop-and-wait 限制)。
   - 上传后 `QUERY` 跳过校验:`README.md`(4,365 B)与 `apps_data/doom/doom1.wad`(4,196,020 B)
     均返回存在且大小匹配(`sent=0 skipped=1`)。
   - 调试期间留有一个 4,096 B 的 `/ext/uptest.bin` 测试片段(未删除;可在文件浏览器删掉)。

## Unverified / 待验

- 屏幕目视内容、方向、颜色、帧率(仅日志确认初始化成功;无照片/人眼确认)。
- PCF8574 五键方向/OK、长按 SELECT=Back、XPT2046 滑动/点击/长按方向与阈值、蜂鸣器/WS2812。
- 重启后 SD 资产是否被 Desktop/Dolphin/IR/SubGhz 正常加载(`L0_NoDb` 回退是否消失)。
- CC1101 315/433.92 收发、IR 收/发、NRF24 #1、BLE 主机配对/串口、外部 `.fap` / mJS 运行、
  WiFi(已明确排除 PSRAM 应用;WiFi 服务仍 enabled=0 默认)、30 min 稳定性。
- 无硬件的 NFC / 125 kHz RFID / iButton / I²S 音频 / 原生 USB。

## 整棵上传结果与重启验证

- **整棵上传**:`upload_sd.py --force --no-query --no-reset` → 3,825 文件 / 29,899,629 B raw,
  `sent=3825 skipped=0 in 1249.1s`,退出 0;无超时/中止/重烧。传输期间设备保持运行。
- **重启(最终 build,上传后)**:串口日志保存于
  `/home/myf/DSH/Dev/div-flipper-artifacts/div-flipper-boot-final.log`;
  - `heap_init` 217+21+32+7 KiB;`Display initialized`、`PCF8574 @0x20 initialized`、
    `FuriHalSd: SD clock requested=1000 kHz actual=1000 kHz`、`card mounted` 均正常;
  - BLE:`BLE profile started`、`BLE App started OK`、`advertising started`、`started=1`、
    `BtSrv ready (enabled=1)`;
  - `All services started` 于 I(3329);`SdUpload: listening ... free=71140 largest=31744`;
  - **资产可读证据**:`AnimationManager: Select 'L1_Painting_128x64' animation`——上传资产前
    同一位置为回退 `L0_NoDb_128x51`,说明 `/ext/dolphin` 动画已由固件正常读取;
  - `/int/.momentum/.notification/.dolphin/.bt/.wifi/.desktop/.power/.lock.screen` 加载无
    `Open failed`/`invalid parameter` 错误;
  - 仍存在的非致命日志:`[E][SubGhzLastSettings] Error open file
    /ext/subghz/assets/last_subghz.settings`(该文件不在 `sdcard.zip` 内)与
    `[W][NotificationSrv] LOAD failed — using defaults`(首次无设置);`sd` 慢读告警里的
    `took ld ms` 是 `CONFIG_NEWLIB_NANO_FORMAT=y` 下 `%ld` 格式化缺陷,非真实耗时。
- 启动后空闲 heap **71,140 B / maxblock 31,744 B**(含 `SdUpload` 6 KB 栈与 8 KB UART ring,
  会话缓冲已释放);比空卡时 54–63 KB 略高。
