# 09 · Flipper Zero 固件全量移植到 ESP32-DIV V2(方案与 M0 脚手架)

状态:**🟢 主路线(2026-12-19 起)· M0/M1/M2 已上机 · M3 进行中** · 目标:**尽可能全量吸收
Flipper Zero 的功能与交互** · 落点 `hw/esp32div-flipper` 分支(工作树
`~/DSH/Dev/rf-lab/rf-lab-div-flipper`;`master` C3 主线与 `hw/esp32div` DIV Arduino/Web
分支已暂时归档,见 [`archive/README.md`](archive/README.md))· 上游基座
`Bacondude117/Flipper32@e420310605410aa951ab03d65a410cc7aedb7277`(**GPL-3.0**,
Sor3nt/Flipper-Zero-ESP32-Port 的活跃续作)

> 本文是**主路线的方案 + 实施台账**;未完成项/优先级以 [`02-plan.md`](02-plan.md) §5.10 为准,
> 执行交接见 [`03-execution.md`](03-execution.md)。
> 既有边界见 [`07-ref-flipper.md`](07-ref-flipper.md)(静态 Sub-GHz 协议子集)与
> [`05-ref-esp32div.md`](05-ref-esp32div.md)(DIV 硬件分支)。
> M0 脚手架与 M1/M2 上机记录在 [`evidence/2026-12-19-flipper-port-m0.md`](evidence/2026-12-19-flipper-port-m0.md)、
> [`evidence/2026-12-19-flipper-port-m1-bringup.md`](evidence/2026-12-19-flipper-port-m1-bringup.md)、
> [`evidence/2026-12-19-flipper-port-m2-usb-rpc.md`](evidence/2026-12-19-flipper-port-m2-usb-rpc.md);
> 显示方向实物确认与休眠修正见 [`evidence/2026-12-19-flipper-physical-confirm.md`](evidence/2026-12-19-flipper-physical-confirm.md)、
> [`evidence/2026-12-19-flipper-display-sleep.md`](evidence/2026-12-19-flipper-display-sleep.md)、
> [`evidence/2026-12-19-flipper-display-sleep-confirm.md`](evidence/2026-12-19-flipper-display-sleep-confirm.md)、
> [`evidence/2026-12-19-flipper-rf-c3-mutual.md`](evidence/2026-12-19-flipper-rf-c3-mutual.md)、
> [`evidence/2026-12-19-flipper-rf-c3-followup.md`](evidence/2026-12-19-flipper-rf-c3-followup.md)(Sub-GHz 与 C3 互测/补测)、
> [`evidence/2026-12-19-flipper-sd-20mhz.md`](evidence/2026-12-19-flipper-sd-20mhz.md)(SD 20 MHz);
> 2026-12-20 P0/内存/范围:[`evidence/2026-12-20-flipper-p0-scope-memory.md`](evidence/2026-12-20-flipper-p0-scope-memory.md)、
> [`evidence/2026-12-20-flipper-capability-matrix.md`](evidence/2026-12-20-flipper-capability-matrix.md);
> 2026-12-20 round 2(无 PSRAM `wlan` 扫描 / NRF24 #2↔#3 空口 / USB-Storage / BadUSB / U2F /
> BruteForce 发射):[`evidence/2026-12-20-flipper-wlan-nopsram.md`](evidence/2026-12-20-flipper-wlan-nopsram.md)、
> [`evidence/2026-12-20-flipper-nrf24-loop.md`](evidence/2026-12-20-flipper-nrf24-loop.md)、
> [`evidence/2026-12-20-flipper-usb-host.md`](evidence/2026-12-20-flipper-usb-host.md)、
> [`evidence/2026-12-20-flipper-subghz-bruteforce.md`](evidence/2026-12-20-flipper-subghz-bruteforce.md)、
> [`evidence/2026-12-20-flipper-capability-matrix-r2.md`](evidence/2026-12-20-flipper-capability-matrix-r2.md);
> 2026-12-20 round 3(C3 对端 BLE/WiFi + no-PSRAM BLE 崩溃/泄漏修复):
> [`evidence/2026-12-20-flipper-ble-c3.md`](evidence/2026-12-20-flipper-ble-c3.md)、
> [`evidence/2026-12-20-flipper-capability-matrix-r3.md`](evidence/2026-12-20-flipper-capability-matrix-r3.md);
> 2026-12-20 round 4(BLE HID / BLE Spam 10 攻击 / WiFi SSID Spam、定向 Deauth、Evil Portal):
> [`evidence/2026-12-20-flipper-blehid-wifi-spam.md`](evidence/2026-12-20-flipper-blehid-wifi-spam.md)、
> [`evidence/2026-12-20-flipper-capability-matrix-r4.md`](evidence/2026-12-20-flipper-capability-matrix-r4.md);
> 代码/工具在 `firmware-flipper/`。

## 0. 结论

1. **要“功能和交互全量吸收”,只能整固件移植,不能在 `firmware-div` 上逐个仿制。**
   Flipper 的 Desktop/锁屏/通知/场景页/输入事件/文件选择器/FAP/脚本/动效是同一套
   Furi 服务与 SDK;TFT 重皮只能“像”,做不到同一套交互。
2. **不重写平台层。** 社区移植已把 Furi 跑在 FreeRTOS 上、HAL 映到 ESP-IDF,并支持
   ESP32-S3 + CC1101 + SD + IR + NRF24 + WiFi/BLE;DIV 缺的是一个 board target。
3. **选 Flipper32 而不是 Sor3nt 原仓库。** Sor3nt 移植仓库 2026-11-14 后归档、无根
   LICENSE;Flipper32 是 2026-12-13 起的续作,GPL-3.0,带 v2.3.5 发布物(2026-12-18),
   合入 287 个后续提交(含共享 SPI 总线卡死修复)。
4. **硬件决定上限**(详见 §3):
   - 软件可直接补齐:显示(ILI9341)、输入(PCF8574 五键 + 长按 SELECT=Back)、SD 1 MHz、
     CC1101、IR、NRF24 #1、WS2812、BLE、WiFi(内存受限)。
   - 需外接模块才能补齐:NFC(PN532/ST25R3916)、I²S 音频、iButton、125 kHz RFID 只读
     (RDM6300 UART)、XPT2046 触摸。
   - 原生 USB 可用:M2 实测 DIV 有**两个 USB-C**——CP2102(UART0 控制台)+ ESP32-S3
     原生 USB(USB-Serial-JTAG `303a:1001`);发送 `qflipper\n` 后切 TinyUSB composite
     `0483:5740` 并跑通 protobuf RPC/截屏流/按键注入/应用启动(M2 证据)。USB HID/MSC、
     完整 125 kHz RFID 模拟/写卡、Flipper Enclave 加密 keystore、无 PSRAM 下的重应用
     (Doom/Wolf3D/部分 WiFi 抓包)仍未实现/未验。
5. **许可**:`hw/esp32div` 已批准分支内直接复用 GPL-3.0;私有自用可行,公开分发前整分支
   需满足 GPL-3.0 并处理既有 RF24 × arduinoFFT 冲突。`master` C3 仍保持清洁室。
6. **与现有 `firmware-div` 的关系**:两套固件(Arduino core 2.0.17 + TFT_eSPI + 49 描述符
   /BLE-only vs ESP-IDF 5.4.1 + Furi)不能同 bin 合并。本方案把 Flipper 固件作为 DIV 的
   Flipper 模式/第二固件先独立推进;`firmware-div` 保留作回滚与 LEGACY,不删除。
7. **2026-12-19 范围拍板(操作者)**:① **暂时不外接模块**——NFC、125 kHz RFID、iButton、
   I2S 音频、第二按键、电池检测不做;当前板子没有的硬件,对应应用**从菜单移除**,不保留
   假入口。② 顺序先板载稳定性/内存与已有功能闭环。③ “完美”= 板上具备的能力按 Flipper
   语义全量验证;无 PSRAM 下内存不足必须预检并明确报错/降级,不能静默 OOM。执行队列见
   [`02-plan.md`](02-plan.md) §5.10 的 P0–P3。

## 1. 上游事实(可核)

| 项 | 事实 |
|---|---|
| 基座仓库 | `Bacondude117/Flipper32`,GPL-3.0,v2.3.5(2026-12-18),默认分支 `main` |
| 固定 commit | `e420310605410aa951ab03d65a410cc7aedb7277` |
| 工具链 | ESP-IDF **v5.4.1**;`./build.sh --board <name> --build-only` |
| 现有板 | T-Embed CC1101、Paradoxt、Fatal Core、ThorChimera、ThorMini、M5Stick S3、Cardputer ADV、Waveshare C6 ×2、DIY、esp32s3_generic |
| 镜像体积 | v2.3.5 `flipper-esp32s3-generic.bin` 3,653,408 B;T-Embed 3,659,120 B |
| 分区表 | `partitions_ota_16mb.csv`:nvs 0x9000/0x6000、phy_init 0xF000、ota_0 0x10000/0x5F0000、ota_1 0x600000/0x5F0000、otadata 0xBF0000、coredump、u2fkeys |
| 显示栈 | `furi_hal_display.c` 只调用 `esp_lcd_new_panel_st7789`(JD9853 也按 ST7789);另路 SH1106/SSD1306;IDF 内置 `esp_lcd` 只有 ST7789/NT35510/SSD1306 |
| 输入栈 | `targets/<board>/target_input.c`:GPIO 按键/编码器/TCA8418 键盘/I²C 电容触摸(CST816S/AXS5106L) |
| 触控 | `furi_hal_touch.c` 只识别 I²C 电容控制器,不支持 XPT2046 |
| 共享 SPI | `furi_hal_spi.c` 支持 `BOARD_CC1101_SPI_SHARED`(SPI2)或 bitbang;`BOARD_SUBGHZ_SPI_HOST` 此前定义但未生效(M0 修正) |
| 无 PSRAM 参考 | Cardputer ADV 配置(`sdkconfig.defaults.m5stack_cardputer_adv`):SPIRAM=n、WiFi/LWIP 缓冲收紧;该板 SubGHz/NFC/NRF 仍是早期 bring-up |
| FAP | ARM 预编译 `.fap` 不能在 Xtensa 运行;须用 `buildFap.sh` 为本 target 重编;mJS 缺 serial/gpio/i2c/spi 绑定 |
| Enclave | Flipper Enclave 桩;AES 加密厂商 keystore(`keeloq_mfcodes`/`nice_flor_s`/`alutech_at_4n`)不能解密 |
| 安全 | 上游 README 警告 “L15Dev/Bitwire” 第三方镜像含恶意后门;只用自构建/可核验 SHA-256 产物 |

## 2. 现有项目盘点与取舍

| 项目 | 结论 |
|---|---|
| `Bacondude117/Flipper32` | **基座**。GPL-3.0、活跃、含 v2.0.0 之后 287 个修复;板列表见 §1 |
| `Sor3nt/Flipper-Zero-ESP32-Port` | 原版(2026-04 起),已归档、无根 LICENSE;仅作参考,不直接刷 |
| `ElicoftZ/Flipper-Zero-meets-M5Stack-Cardputer` | GPL-3.0、活跃;Cardputer/Cardputer ADV(无 PSRAM)配置与内存裁剪的参考实现 |
| `Filip1x3/Momentum-Firmware-ESP32-Port` | 实验性 Momentum 风格移植,基于 Sor3nt;仅参考 |
| `h-RAT/Willy_Firmware_V2_...` | 非 Flipper 固件的替代固件;不采用 |
| `BruceDevices/firmware` | AGPL-3.0 的 ESP32 多工具固件;不是 Flipper 代码移植;不采用 |
| `ICBizLabs/ESP32-DIV-KILAZ` | 同硬件的 DIV V2 固件,采用 Flipper `.sub/.ir` 格式;可参考格式兼容,不做基座 |
| 本仓库 `firmware-div`(DIV 分支) | Arduino 2.0.17 + TFT_eSPI + 49 工具/BLE-only;已引入 Flipper 36 静态 SubGHz 协议;保留作 LEGACY/回滚 |

## 3. ESP32-DIV V2 硬件映射(R1 实测,2026-12-05)

| 功能 | DIV V2 实测 | Flipper32 目标配置 | 结论 |
|---|---|---|---|
| MCU/Flash/RAM | ESP32-S3-WROOM-1U-N16;16 MB Flash;**无 PSRAM**;R1 空闲 heap 290,144 B / maxblock 253,940 B | `sdkconfig.defaults.esp32div`:SPIRAM=n、UART0 控制台、WiFi/LWIP 裁剪 | ⚠️ RAM 是头号风险 |
| 分区 | 现表 8 MB:nvs 0x9000/0x5000、otadata 0xE000、app0/1 各 0x330000、spiffs、coredump | `partitions_ota_16mb.csv`(ota 槽各 0x5F0000) | **必须 USB 重分区**;镜像 3.65 MB > 现槽 3.34 MB |
| 显示 | ILI9341 240×320 SPI:SCK36/MOSI35/MISO37/CS17/DC16/RST=0/BL7;stock `TFT_ROTATION=2`(竖屏 MY\|BGR) | `BOARD_DISPLAY_ILI9341`;**横屏(天线在左)= TFT_eSPI rotation 3(MADCTL MV\|MX\|MY\|BGR = 0xE8,320×240)**、`esp_lcd_panel_ili9341.c` | ✅ 新增驱动;用户要求天线左/横屏;128×64 UI 等比缩放 312×156 居中;PCF 按键方向按 90° 重映射 |
| 输入 | PCF8574 @0x20(I²C SDA8/SCL9):LEFT=bit3, RIGHT=bit4, DOWN=bit5, SELECT=bit6, UP=bit7, 低有效;五键 20/20 通过 | `targets/esp32div/target_input.c`:轮询 PCF;`BOARD_INPUT_DPAD 1` | ✅;⚠️ **无 BACK 键**,长按 SELECT 发 Short-Back(代价:无 Long-Ok) |
| 触摸 | XPT2046 与 TFT 共 SPI,CS18,无 IRQ;校准通过 | `BOARD_TOUCH_XPT2046 1`;`target_input.c` 内 SPI2 设备+手动 CS+手势(滑动=方向/点击=OK/长按=Back) | ✅ 驱动已写并编译通过;⚠️ 原始轴方向/阈值待上机校准 |
| SD | SPI3:SCK12/MISO13/MOSI11/CS10/CD38;stock 4 MHz 挂载失败、1 MHz 成功 | `BOARD_SD_BUS_NOT_SHARED`、`BOARD_SD_SPI_HOST SPI3_HOST`、`BOARD_SD_SPI_FREQ_KHZ 20000` | ✅ Flipper 移植 IDF SDSPI 实测 20 MHz 挂载/读写稳定(SC16G,3 次硬复位一致;大文件 RPC 读 56→~115 KiB/s,2026-12-19) |
| CC1101 | SPI 12/13/11,CS5,GDO0=6,GDO2=3;无频段切换脚 | `BOARD_PIN_CC1101_*`、`BOARD_SUBGHZ_SPI_HOST SPI3_HOST`(M0 补丁) | ✅共用 SPI3;Flipper 移植版 315/433.92 Princeton 双向已与 C3 互测通过(2026-12-19) |
| NRF24 | 3 模块:#1 CE15/CSN4;#2 CE47/CSN48(TX 弱,GPS 冲突);#3 CE14/CSN21(**与 IR 14/21 冲突**) | 仅启用 #1;#2/#3 CSN 拉高去选通,退出时 14/21 恢复给 IR | ✅ #1 probe + Spectrum 柱通过;⚠️ 单模块;3 路并发能力不在 Flipper 移植内 |
| IR | TX14/RX21,RMT 实测收发通过 | `BOARD_PIN_IR_TX 14`、`BOARD_PIN_IR_RX 21` | ✅(与 NRF#3 互斥) |
| WS2812 | GPIO1 ×4 级联(2026-12-26 现场确认 4 颗) | `BOARD_PIN_WS2812_DATA 1`、count 4;反馈层逐像素点亮前 N 颗作 RSSI/能量条 | ✅ RMT DMA 4 颗点亮/信号条/环境灯恢复现场确认(用户口头);单颗旧配置 count=1 只亮 1 颗 |
| 电源/电池 | IP5306;`BATTERY_ADC_PIN=-1`;R1 确认**无电芯** | 电源桩:`BQ27220_ADDR=0x00`,无 ADC | ⚠️ 无电量显示/IP5306 未驱动 |
| 音频 | 无 I²S codec/扬声器;GPIO2 无源蜂鸣器(与可选电池 ADC 共用) | `BOARD_HAS_SPEAKER 0`;`BOARD_HAS_BUZZER 1` / `BOARD_PIN_BUZZER 2`(patch 泛化 speaker 蜂鸣器分支) | ✅ 提示音/按键音;媒体 PCM 仍需外接 I²S DAC(M4) |
| NFC / 125k / iButton | 官方 shield 无 | `BOARD_HAS_NFC/RFID 0` | ⬜ 外接 PN532/ST25R3916、RDM6300、1-Wire 触点(M4) |
| USB | **两个 USB-C**:① CP2102 串口桥(`/dev/ttyUSB0`,UART0 控制台/SdUpload);② ESP32-S3 原生 USB-Serial-JTAG(GPIO19/20,`303a:1001`,`/dev/ttyACM*`)。发送 `qflipper\n` 后切 TinyUSB composite `0483:5740`(HID+CDC+MSC)+ qFlipper RPC | UART0 控制台 + 原生 USB qFlipper bridge/RPC | ✅ M2 实测:qFlipper bridge、CDC RPC、128×64 截屏流、按键注入、应用启动、存储读写;HID/MSC 功能未验 |
| 重启按钮 | GPIO0 是 TFT_RST(stock `TFT_RST=0`),非物理按键 | `BOARD_PIN_BUTTON_BOOT 0` 仅占位 | ⚠️ 深睡唤醒/关机路径待解 |

## 4. M0/M1/M2 已落地(2026-12-19 编译并上机)

全部在 `firmware-flipper/`(M1 新增串口 SD 上传与无 PSRAM 内存裁剪;M2 新增原生 USB RPC 工具与内存修复):

| 文件 | 内容 |
|---|---|
| `fetch_upstream.sh` | 按 pin 拉取 Flipper32 到仓库外沙箱(默认 `~/DSH/Dev/flipper32-div`) |
| `apply.sh` | 校验 pin 后复制 overlay + 幂等应用 patch |
| `overlay/components/furi_hal/boards/board_esp32div.h` | §3 的引脚/能力表;`BOARD_INPUT_DPAD 1`;无 PSRAM/无电池/无 NFC 标记;M2 加 `BOARD_ANIMATION_FRAME_RAM_BUDGET 4096`(无 PSRAM 动画帧上限)、`BOARD_BT_DEFAULT_DISABLED 1`(首次启动默认关 BLE,锁屏菜单按需开);显示/按键按最终需求设为横屏(天线在左,MADCTL `0xE8`,320×240,BGR)、`BOARD_INPUT_DPAD_ROTATE 1` |
| `overlay/components/furi_hal/esp_lcd_panel_ili9341.{c,h}` | ILI9341 `esp_lcd_panel_t` 实现(TFT_eSPI/Adafruit 标准初始化序列) |
| `overlay/targets/esp32div/target_input.c` | PCF8574 轮询、20 ms 级去抖、Press/Long/Repeat/Short/Release;长按 SELECT → Back;启动时已按住键忽略;`BOARD_INPUT_DPAD_ROTATE=1` 时按横屏天线左旋转逻辑键(bit7→Left,bit5→Right,bit3→Down,bit4→Up);XPT2046 滑动/点击/长按手势(共享 TFT SPI2,持全局总线锁;方向仍待实机校) |
| `overlay/sdkconfig.defaults.esp32div` | 16 MB、双 OTA 16 MB 表、SPIRAM=n、UART0/CP2102 控制台、WiFi/LWIP/Bluedroid 收紧(无 PSRAM) |
| `overlay/components/furi_hal/esp32div_sd_upload.{c,h}` | 460800 串口 SD 上传任务(`SDUP` 触发,raw-DEFLATE 4 KiB 块 + ROM tinfl,NACK 重发;无原生 USB OTG 的补偿工具) |
| `patches/0001-esp32div-board.patch` | `furi_hal_display.c`(ILI9341 分支 + stripe 宏 + LCD MISO)、`CMakeLists.txt`、`furi_hal_spi.c`(让 `BOARD_SUBGHZ_SPI_HOST` 生效)、`furi_hal_speaker.c`(蜂鸣器分支泛化)、`build.sh`、`winbuild.py`、`fam_config.py`(排除 NFC 与无 PSRAM 板的 `wlan`/`streaming`)、`wifi/wlan_hal.c` 弱桩、`main/CMakeLists.txt`+`main/app_main.c`(启动 `SdUpload`);M2 加 `animation_storage.c`(动画帧 RAM 上限 + 失败释放防未初始化指针)、`btshim/bt_settings.c`(DIV 默认 BLE 关)、`qflipper_bridge.c`(堆水位日志;RX chunk 1 KB)、`rpc_gui.c`(堆日志 + 截屏流 OOM 空指针防护);M2 后续加 `furi_hal_display.c` 休眠黑帧(背光 R34 旁路无法完全关断,休眠清黑 GRAM 并暂停 commit/draw)、`furi_hal_subghz.c`(RMT TX marker 从 flash const 移到 DRAM,修复 `CONFIG_RMT_ISR_IRAM_SAFE` 下异步发射被 `rmt_transmit` 拒绝) |
| `build_div.sh` | 检查 IDF v5.4.1、调用 fetch/apply、构建并校验产物/槽上限、打印 sha256 |
| `flash_div.py` + `tests/test_flash_div.py` | 备份/校验/恢复/全量烧录闸门:16 MiB 备份+sha256、app/bootloader/分区表校验、写 `0x0/0x8000/0x10000` + `ota_data_initial.bin`(或擦 otadata);10 个主机测试 |
| `upload_sd.py` | 主机端串口 SD 上传:按 zip 文件树写 `/ext`、CRC32/size 校验、`--only/--exclude/--no-reset`、断点 QUERY 跳过 |
| `div_rpc.py` + `tests/test_div_rpc.py` | 主机端 Flipper RPC 客户端(原生 USB):自动经 USJ 触发/复位拉起 qFlipper bridge,手写 protobuf 编解码;`ping/info/lock/screen/key/app/ls/cat/reboot` 与库 API(截屏流 128×64 PNG、按键注入、存储读写);6 个主机测试 |

**已上机(2026-12-19,ESP32-DIV V2 `/dev/ttyUSB0`)**:

- **Build PASS(M1 最终;M2 修复后见下)**:IDF v5.4.1;M1 时 `furi_esp32.bin` **2,611,264 B = 41% / 0x5F0000 槽**;
  M2 最终(2026-12-19,横屏天线左+按键旋转)**2,611,952 B(0x27DAF0,42.0%)**,sha256 `114f9cef…d778`;
  显示休眠修正(2026-12-19)**2,611,904 B(0x27DAC0,41.95%)**,sha256 `c9d6a1bd…0d7b1`;
  Sub-GHz 互测修复(2026-12-19)**2,611,904 B(0x27DAC0,41.95%)**,sha256 `0ba446d6…c1d673`;
  SD 20 MHz(2026-12-19)**2,611,904 B(0x27DAC0,41.95%)**,sha256 `3e47e475…6d37`;
  静态 `.dram0.bss` 67,448 B / `.dram0.data` 27,332 B / `.iram0.text` 96,667 B,
  `heap_init` 217+21+32+7 KiB。启动空闲 heap:BLE 默认关 + 动画 4 KiB 预算下 **~126.9 KiB**
  (BLE 开时 71.2 KiB;含 `SdUpload` 6 KB 栈 + 8 KB UART ring)。
- **备份/烧录**:16 MiB 原片备份 sha256 `81ac3a9f…256d` + `verify_flash` 通过;`flash-full` 重分区
  (16 MB 双 OTA)+ 写 app/otadata + verify 通过;NVS 未擦。
- **启动**:到 `All services started`(~3.0 s)无 panic;显示初始化 / PCF8574 / SD 1 MHz 挂载 /
  BLE 广播(`BLE App started OK`,`started=1`,`BtSrv ready enabled=1`)均出现在日志;此前
  BLE `Malloc failed` 与 `/int` 保存错误在内存裁剪后消失。
- **串口 SD 上传**:460800 实测小批量/1 MiB 文件 CRC 校验通过;整棵 `sdcard.zip` 结果见 M1 证据。
- **M2(2026-12-19,原生 USB RPC)**:
  - 两个 USB-C 同时枚举:CP2102(`10c4:ea60`)+ ESP32-S3 原生 USB-Serial-JTAG(`303a:1001`);
    向原生口写 `qflipper\n` → 设备回调 `qflipper: starting bridge`,重枚举为
    `0483:5740`(“Flipper_Devices_Inc._Spark_FZESP32”,HID+CDC+MSC)-> RPC session。
  - RPC:`ping`/`device_info`(2.3.5、board=esp32div、radio_alive=true)、存储 `list/info/read/write`
    (/ext 14.8 GiB;README 4,365 B;`.bt.settings` 读写)、`reboot`、GUI 截屏流(1024 B
    128×64 帧,orient=0)与按键注入(OK/BACK/UP)全部通过;主机工具 `div_rpc.py`。
  - 通过 RPC 截屏验证:`Desktop`(内置回退动画)→ `OK` 应用菜单(Settings/Apps/Sub-GHz)→
    `BACK` 返回 Desktop;锁屏菜单(Enable Bluetooth/Enable WiFi/Disable qFlipper);
    `app_start("subghz")` → `Read` 扫描页(433.92 MHz / AM650);`infrared` 与 `nrf24`
    菜单可进可退(`Loader App returned: 0`)。显示提交日志 `avg=58 ms max=111 ms / 60–120 frames`。
  - **内存修复**:SD 海豚动画每帧读入堆(实测动画 1.8–49.5 KiB,最大 `L3_Freedom_2…` 49,461 B),
    随机选大图会把启动堆从 71 KiB 打到 ~32 KiB,导致 LoaderMenu/SubGHz OOM;加 4 KiB
    帧预算,超预算回退内置 `L1_Tv_128x47`。BLE 栈(Bluedroid+serial profile)实测占
    **~55.8 KiB**(BLE on 启动 heap 71,152 B vs off 126,888 B);DIV 默认 BLE 关,
    锁屏菜单 “Enable Bluetooth” 按需启动(`bt_start_stack`),打开后 heap 掉到 ~43 KB
    (实测)、设置写回 enabled=1;本板 BLE 开着时不能同时跑重应用 + USB RPC。
  - **修 RPC 截屏流 OOM 崩溃**:堆耗尽时 `start_screen_stream` 的 `malloc` 返回 NULL 后写
    `data->size` 触发 StoreProhibited;现在分配失败返回 `PB_CommandStatus_ERROR` 不下发帧。
  - **显示/按键最终方向(2026-12-19)**:用户要求**天线在左、横屏**。相对 stock 竖屏(`MY|BGR`,`0x88`)逆时针 90°,改为 TFT_eSPI rotation 3 = `MV|MX|MY|BGR`(`0xE8`),`BOARD_LCD_H_RES/V_RES=320×240`、`SWAP_XY=true`、`MIRROR_X=true`、`MIRROR_Y=true`、`COLOR_ORDER_BGR=true`;UI 等比 312×156 居中,stripe buf 5,120 B,启动 heap 126,984 B。PCF 物理位保持 stock(bit7/5/3/4/6),`BOARD_INPUT_DPAD_ROTATE 1` 把逻辑键旋转:bit7(朝天线)→Left、bit5→Right、bit3→Down、bit4→Up、SELECT→Ok;XPT2046 猜测同步旋转(`SWAP_XY=1, INVERT_Y=1`,未校准)。中间竖屏修正记录在 [`evidence/2026-12-19-flipper-display-fix.md`](evidence/2026-12-19-flipper-display-fix.md),最终版证据 [`evidence/2026-12-19-flipper-landscape-left.md`](evidence/2026-12-19-flipper-landscape-left.md);实物确认见 [`evidence/2026-12-19-flipper-physical-confirm.md`](evidence/2026-12-19-flipper-physical-confirm.md)。
  - **空闲熄屏全白修正(2026-12-19)**:用户反馈 30 s 无操作后屏幕全白、按键恢复。串口日志确认 `set_backlight(0)`/LEDC duty 0/`DISPOFF+SLPIN` 均执行;对照上游 V2 原理图,LEDK 经 **R34 10R** 直通 GND(与 GPIO7 驱动的 Q4 SI2302 并联),背光无法完全关断,面板 blanking 后在残余背光下呈白色。改为休眠时清黑 GRAM(私有 640 B DMA 行缓冲、逐行拿总线锁)、不进入 DISPOFF/SLPIN、休眠期间丢弃 commit/直接 RGB565 绘制并失效帧缓存,唤醒重绘。已烧录并通过启动/空闲转换日志;用户现场确认休眠黑屏、按键恢复原画面([确认证据](evidence/2026-12-19-flipper-display-sleep-confirm.md))。证据 [`evidence/2026-12-19-flipper-display-sleep.md`](evidence/2026-12-19-flipper-display-sleep.md)。
  - **SD 时钟 1 MHz → 20 MHz(2026-12-19)**:`board_esp32div.h` 的
    `BOARD_SD_SPI_FREQ_KHZ` 由 1000 改为 **20000**(旧值是 stock/Arduino 4 MHz 失败后的保守值;
    Flipper 的 IDF SDSPI 实测 4 MHz/20 MHz 均可挂载)。卡 SC16G 日志
    `requested=20000 actual=20000 (card max=20000)` / `Speed: 20.00 MHz`;RPC 读 321 KB 文件
    1 MHz 56.1 KiB/s → 20 MHz **~115 KiB/s**(2.08×),16 KB 读/写约 2.3×;3/3 次硬复位挂载、
    3 次大文件读 sha 一致、10/10 轮 16 KB 随机写读回一致、20 MHz 下 Sub-GHz 接收回归通过。
    证据 [`evidence/2026-12-19-flipper-sd-20mhz.md`](evidence/2026-12-19-flipper-sd-20mhz.md)。
  - **主机测试**:`firmware-flipper/tests` 16 tests OK(10 flash + 6 RPC 编解码)。
- **M3 起步(2026-12-19,Sub-GHz 与 C3 互测)**:
  - DIV Flipper `Sub-GHz → Read`(AM650)在 433.92 与 315.00 均解出 C3 YS-RF34DL 的
    24-bit Princeton 固定码:两组码 `555503`(C3 id1/id21)、第二组 `155530`/`0F0F0F`
    均逐位一致,`TE=348us, Guard_time=28`;DIV 控制台 `DECODE SUCCESS` 每轮 6–7 帧。
  - DIV Flipper 发射(RPC `Sub-GHz RPC` 场景加载 `.sub`,Princeton 24-bit `Key=0x555503/
    0x155530/0x0F0F0F`,TE 348,GT 28,持续 2.5 s)被 C3 接收:`RX id=1 433M 5555034A`、
    `RX id=21 315M 5555034A`、`RX id=2 433M 1555304A`、`RX id=22 315M 0F0F0F4B`
    (末字节为 YS 模块重算的 osc 参数)。
  - 首次发射失败定位并修复:`static const tx_marker` 位于 flash,`CONFIG_RMT_ISR_IRAM_SAFE`
    要求 RMT payload 在内部 RAM → `rmt_transmit` 返回 `ESP_ERR_INVALID_ARG`;改为 DRAM
    `static uint8_t` 后四个用例全通过。旧 DIV Arduino 固件 433.92 不通,移植版双频段双向通。
  - 补测(2026-12-19,同固件 `0ba446d6`):GUI `Saved → Emulate → 按住 OK` 回放
    `rf_c3_433.sub`/`rf_c3_315.sub`,C3 收到 `RX id=1 433M`/`RX id=21 315M`;
    Frequency Analyzer 在 C3 `LONG 1`/`LONG 21` 持续发射时分别读到 433.948 MHz /
    314.999–315.019 MHz(停止后历史 433.889 MHz);Read RAW 在 315 录下 C3 `SEND 21`
    并保存 `RAW_oh_no_habar.sub`(12,414 B,2,661 samples,2,717 ms,内含 12 帧完整
    0x555503),再从 Saved 回放 RAW 被 C3 解为 `RX id=21 315M 5555034B`。注意 C3
    `LONG` 连续波形末 bit low 约 1.37 ms(非 0.35 ms),其 RAW 回放会解成 `555502`(id=27)。
    RF Spectrum 实测在本板无 PSRAM 下无法启动:`subghz_spectrum.c` 仅从
    `MALLOC_CAP_SPIRAM` 分配 153,600 B fb + wf → NULL,界面报
    `Unable to start RF Spectrum` 后返回菜单(无崩溃;补测证据同下)。
  - 证据 [`evidence/2026-12-19-flipper-rf-c3-mutual.md`](evidence/2026-12-19-flipper-rf-c3-mutual.md)、
    [`evidence/2026-12-19-flipper-rf-c3-followup.md`](evidence/2026-12-19-flipper-rf-c3-followup.md)。
  - **2026-12-20 P0/内存/范围(修前 `1d03b912…f510` / 终版 `4fb52f2c…f458`,2,610,944 B)**:
    无电池假 UI(桌面电量/Interface Battery Icon/Power Battery Info+Limit Charge)与死
    `wlan` 入口(Settings Update Firmware / Lock Web-Filesystem)移除;loader 菜单选中
    应用后先释放 ~24 KB 再启动;启动前堆预检(Sub-GHz 68 KiB、IR 48 KiB、BLE spam 42 KiB、
    Archive 26 KiB、BadUSB 24 KiB、JS 20 KiB、Desktop 16 KiB、其余 8 KiB+stack),不足弹
    `Out of Memory` 对话框且不阻塞 loader/RPC;BLE 关闭时 `bt_handle_stop_stack` 真正释放
    ~55 KB;21 个内置应用扫测无错误;RF Spectrum 改为内部 RAM 条带渲染(wf 4 KiB + stripe
    2.5 KiB,首扫 315 MHz/退出堆恢复,BACK 回 Sub-GHz 菜单);NRF24 #1 在拉高 #2/#3 CSN
    后 probe/频谱通过,退出恢复 IR 引脚;Playlist(433+315)被 C3 收到 id=1/21,Jammer 启停、
    Bruteforce 菜单通过;首轮 30 min soak 在 1298 s 暴露 JS Runner 退出视图 UAF
    (`js_app_free` 先释放 console/loading view 再 `view_dispatcher_remove_view`,GUI 重绘并发
    访问已释放 view 触发 CacheError),改为先摘除再释放后 80 轮 JS 专项 + 终版 30 min soak +
    heap floor 通过;Read RAW 433.92 捕获/保存/回放通过(终版固件,C3 回放 id=1 433M 5555034B)。证据
    [`evidence/2026-12-20-flipper-p0-soak30.md`](evidence/2026-12-20-flipper-p0-soak30.md)、
    [`evidence/2026-12-20-flipper-readraw-433.md`](evidence/2026-12-20-flipper-readraw-433.md)、
    [`evidence/2026-12-20-flipper-p0-scope-memory.md`](evidence/2026-12-20-flipper-p0-scope-memory.md)、
    [`evidence/2026-12-20-flipper-capability-matrix.md`](evidence/2026-12-20-flipper-capability-matrix.md)。
  - **2026-12-20 round 2(终版 `9296fd23…21eb`,3,007,904 B / `0x2DE5A0`,48.31%)**:
    - `wlan` 应用裁剪编入(`BOARD_HAS_WLAN_APP 1` / `BOARD_WLAN_NO_PSRAM 1`):延迟视图、场景大数组
      堆化、表项上限收紧、WiFi 缓冲最小化(static_rx=2/dynamic_rx=2/dynamic_tx=2/rx_mgmt=1/
      mgmt_sbuf=6)、WlanHal 队列 8、`LOADER_MIN_WLAN 40 KiB` 预检;实测 `Select Wifi` 真实 STA
      扫描列出 14 AP(含 `Mark`/`RF-Lab-1B59`),连续 3 轮打开/扫描/退出退出堆稳定 65,632 B;
      `webfs`/`update` 参数入口可进可退;带 RPC 截屏流最低 free ~6 KB。
    - NRF24 自检 `app_start("nrf24","selftest")`:三模块 SPI probe 通过;`#3↔#2` 在 ch76/1Mbps/
      PA_MIN 下双向各 20/20 包 TX_DS/RX/payload 匹配(AA+CRC 与 no-AA 均 20/20),PASS。
    - USB 主机侧:USB-Storage 主机只读挂载 `/dev/sdb1`(14.8 GiB)读回 RPC 标记文件一致;
      BadUSB 经 bench `run:<path>` 参数自动运行 SD Duckyscript,`046d:c529` HID 键盘被
      `usbhid-dump` 捕获到 `rflab` 按下/抬起报告;U2F 应用启用(`_boards_with_u2f` 加 `esp32div`),
      `0483:5741` HID 枚举通过,hidraw INIT 返回 nonce/CID/version/caps、PING 回显 `hello`。
    - Sub-GHz BruteForce 4.0 `PT2262 24bit 433MHz` 实际发射:UI `0022→0090/6561`,对端 C3
      433M 收到 8 帧变化码 `00000350…01000350`(C3 标 `bad frame`,仅验发射/码字步进)。
    - 30 min soak:1808.3 s / 196 轮 / 392 次启动 / 49 次菜单检查,RPC 失败 0、短截屏 0、
      日志错误 0,heap 启动最低 83,032 B / 停止最低 78,088 B;见
      [`evidence/2026-12-20-flipper-round2-soak30.md`](evidence/2026-12-20-flipper-round2-soak30.md)。
    证据 [`evidence/2026-12-20-flipper-wlan-nopsram.md`](evidence/2026-12-20-flipper-wlan-nopsram.md)、
    [`evidence/2026-12-20-flipper-nrf24-loop.md`](evidence/2026-12-20-flipper-nrf24-loop.md)、
    [`evidence/2026-12-20-flipper-usb-host.md`](evidence/2026-12-20-flipper-usb-host.md)、
    [`evidence/2026-12-20-flipper-subghz-bruteforce.md`](evidence/2026-12-20-flipper-subghz-bruteforce.md)、
    [`evidence/2026-12-20-flipper-capability-matrix-r2.md`](evidence/2026-12-20-flipper-capability-matrix-r2.md)。
  - **2026-12-20 round 3(C3 对端 BLE/WiFi,终版 `86a01555…ced4`,3,007,744 B / `0x2DE500`,48.31%)**:
    - 用 RF-Lab C3(`fw=0.7.2 build=68b2bf5`)做 BLE 外设/扫描器与 AP 对端;测试后 C3 4 MiB 整片备份
      (`f29b6d66…5455`)已写回并 `verify_flash` digest matched,RF-Lab 0.7.2 恢复、BLE adv=yes、
      STA Mark 192.168.5.159、码库 29/64、保存凭据未擦(未执行 `WIFI CLEAR`;恢复后按 STA 优先为
      `ap_on=0`)。
    - 修复 no-PSRAM BLE 两处真实缺陷:① `ble_spam` 启动全部分配 9 view + 加载 SD UUID 表(~16.4 KiB)
      导致 RPC 活跃时 free ~47.5 KiB,Bluedroid 需要 ~51.8 KiB → `BT_OSI calloc failed` /
      `assert failed: list_begin`,coredump 0xbf2000;改为场景延迟视图(`ble_spam_ensure_view`)、
      no-PSRAM 跳过 SD UUID 表、BLE HAL/btshim 64 KiB 可用堆预检、loader `LOADER_MIN_BLE_SPAM`
      42→64 KiB(不足则明确 OOM 提示)。② `esp_bt_controller_disable()` 后状态为 `INITED` 而非
      `IDLE`,旧 deinit 条件永不执行 → 每次停止泄漏 ~30 KiB(Walk 停止后 free 38,388、退出 53,120 B,
      下次启动被预检拒绝);改为 `INITED` 时 `esp_bt_controller_deinit()` 并记录启动前
      `s_bt_was_enabled` 仅必要时恢复串口栈。修复后 Walk stop free 68,180 / 退出 82,860 B,
      Spam stop free 71,820 / 退出 82,876 B;同一启动 2 轮 Spam(40 包)+Walk+退出后 free 均
      82,988 B,无泄漏/panic。
    - 实测:DIV BLE Walk 扫描(`BLE Scan (32)`)列出 C3 `RF-Lab-1B59`(-66 dBm),连接 BLE MAC
      `50:78:7D:62:1B:5A` 成功,`Service discovery complete: 3 services`(Generic Access/Generic
      Attribute/C3 `5A3D0001-7C1F…`)、MTU 200;期间 C3 `adv=no`,退出后 `adv=yes`。
    - DIV BLE Spam `Apple Device Popup`:DIV 计数 172 包(UI `Apple Device / Beats Studio 3 /
      Packets 102`),C3 临时 NimBLE BLE 扫描器空口捕获 164 条 `1EFF4C00071907…` Apple 广播
      (type=1 随机地址,RSSI -46~-57),覆盖 27/27 Apple device ID。
    - DIV 锁屏 `Enable Bluetooth`:Flipper BLE 串口广播 `Flipper Spark`(MAC `80:45:6b:43:c1:e6`,
      ADV `020106030380300E09…` = Flags + UUID 0x3080 + Complete Local Name)被 C3 扫描器捕获 3 次;
      `Disable Bluetooth` 后 `advertising stopped`/`BLE stack stopped`。
    - DIV `wlan` STA(中间固件 `45661096…7460`,wlan 代码同终版)通过 SD 保存密码连接 C3 AP:
      WPA2-PSK、bssid `50:78:7D:62:1B:59`、ch2、IP `192.168.4.2`、gw `192.168.4.1`;
      UI 进入 `Network Scan / ARP Scan` 界面;C3 侧 `clients=0→1`。未验:攻击场景/WebFS/OTA/
      扫描实际结果/掉线回退。
    - 证据 [`evidence/2026-12-20-flipper-ble-c3.md`](evidence/2026-12-20-flipper-ble-c3.md)、
      [`evidence/2026-12-20-flipper-capability-matrix-r3.md`](evidence/2026-12-20-flipper-capability-matrix-r3.md)。
  - **2026-12-20 round 4(BLE HID / BLE Spam / WiFi 攻击,终版 `b8f8dff4…09c7`,3,007,088 B / `0x2DE270`,48.30%)**:
    - BLE HID:BadUSB BLE 模式(自定义 `DIV-HID3`/MAC `50:78:7d:62:1b:5c`)与 C3 ESP-HID 主机
      LE SC Numeric Comparison 配对(`sec_level=0x4`),收到 15 条 HIDIN 报告(`rflab`+Enter 及
      Consumer/Mouse 零报告);修 `BT_GATT_MAX_SR_ATTRIBUTES=40`、`ble_hid_ext_profile` 参数应用、
      BadUSB 延迟视图、退出停 BLE 栈泄漏。限制:RPC/bridge 活跃时堆不足配对超时 `0x66`,需关闭
      RPC/独立运行;仅 C3 主机未验手机/PC。
    - BLE Spam:同一次启动跑 10 种 Spam(Apple Popup/Action NotYourDevice、Google FastPair、
      MS SwiftPair、Samsung Buds/Watch、Xiaomi QuickConnect、Pair Spam、Pair Spam Rickroll),
      DIV 每项 74–81 包、HAL 停止后 free 78,980 B 稳定、退出 90,036 B/min 14,672;
      C3 NimBLE 扫描器空口捕获 `apple_device=74,apple_action=75,fastpair=76,swiftpair=75,
      samsung_buds=73,samsung_watch=76,xiaomi=76,pair_spam_name=346,other=157`。
    - WiFi:`SSID Spam(Funny)` UI `Frames 1101`,C3 monitor 30 s 捕获 149 个不同假 SSID/402 beacon;
      定向 `Deauth` 对 C3 AP `DIV-TEST-AP` ch1,长按 OK ~5 s DIV `frames=1942`,C3 `deauth=963/
      disassoc=961`(reason 0x01/04/06/07/08/0a/0d/0f/12/28);`Evil Portal` AP 192.168.4.1/24、
      DHCP 分配 192.168.4.2、DNS hijack(example.com→192.168.4.1)、GET `/` 200 3,733 B 完整
      HTML(C3 收到 3,843 B)、POST `/post` 捕获 `lab@test.local / ***` 并返回 3,704 B(C3 3,814 B)、
      `/generate_204`→302(C3 123 B),退出 free 72,568 B。
    - 关键修复:no-PSRAM Evil Portal 跳过 20 KiB DNS cache;**DMA-capable 内部堆耗尽**导致
      DHCP `udp_sendto -1` / `esp_wifi_internal_tx ESP_ERR_NO_MEM` / HTTP body 发不出 →
      把 DNS/HTTP 栈放 RTC fast RAM,并将 Evil Portal HTTP 层替换为本地 raw-socket 最小服务器
      (一次头发送 + Content-Length 体,无 chunked/数十次小 send/httpd_data);AP 使用默认
      192.168.4.1/24 与默认 DHCPS;TCP WND/SND 2880、OOSEQ off、OVERSIZE QUARTER_MSS;
      RPC 截屏流低堆 guard(返回 ERROR 不崩溃);SDUP UART RX ring idle 1024/session 8192 回归。
    - C3 4 MiB 备份恢复 verify OK(fw=0.7.2 build=68b2bf5,BLE adv=yes,STA Mark 192.168.5.159,
      codebook 29/64,未 `WIFI CLEAR`/未擦 NVS)。
    - 证据 [`evidence/2026-12-20-flipper-blehid-wifi-spam.md`](evidence/2026-12-20-flipper-blehid-wifi-spam.md)、
      [`evidence/2026-12-20-flipper-capability-matrix-r4.md`](evidence/2026-12-20-flipper-capability-matrix-r4.md)。
- **未验**:长按 SELECT=Back 手感、XPT2046 方向/阈值、蜂鸣器/WS2812、
  IR 学习/发射空口、Sub-GHz 其它协议族/TPMS/多键/Jammer 实效、
  RF Spectrum 实物彩色画面目视、BLE 手机/PC 配对与串口数据交互、BLE HID 真机/RPC 活跃配对、
  Ble Spam Walk/Auto Walk/Tracker/Geiger/Airoha RACE 与手机实际弹窗、WiFi Smart Deauth/
  Deauth All/SAE Flood/Handshake/ARP/端口扫描/WebFS/OTA/掉线回退、Evil Portal Router verify/
  Karma/Bridge/DHCP option 114/真机 captive portal、
  外部 `.fap`/mJS、BadUSB 真实桌面注入、U2F REGISTER/AUTHENTICATE、
  USB-Storage 主机写入/物理退出、NFC/I²S/iButton/RDM6300(硬件缺口)、
  GPL/第三方 Notice 全量清理。

## 5. 路线与门禁(按 gate,不以日历)

| 阶段 | 内容 | 退出条件(gate) |
|---|---|---|
| **M0 脚手架** | 本文 + `firmware-flipper/` 文件 | 文件可被 `apply.sh` 幂等应用到 pin checkout(2026-12-19 沙箱 apply + IDF 5.4.1 构建通过;见 M0/M1 证据) |
| **M1 能开机** | 装 IDF 5.4.1;编译 `esp32div`;整片备份→重分区→烧录;串口启动日志;ILI9341 出图(**Device PARTIAL 2026-12-19**:已开机到全部服务/BLE/SD 挂载/串口上传,并经原生 USB RPC 截屏确认 Desktop;实物屏幕目视+PCF 手感待验) | build 通过;app < 槽;启动无 panic;屏幕显示 Flipper Desktop;按键移动菜单;SD 挂载成功(现 20 MHz) |
| **M2 交互完整** | 显示方向/颜色/帧率;Back 映射可用性(长按 SELECT);WS2812;设置持久化(SD);Flipper 内置应用与 `sdcard.zip` 资产 | Flipper 桌面/设置/文件浏览器/SubGHz/IR 可达;PCF 五键+长按返回无卡键;连续 30 min 不崩 | **进行中(2026-12-19)**:原生 USB RPC + 截屏流已验证 Desktop/应用菜单/锁屏菜单/Sub-GHz Read/Infrared/NRF24 启动与返回;内存修复(动画 4 KiB 预算、BLE 默认关);屏幕方向/颜色与 PCF 方向已现场确认;空闲休眠全白改为黑帧休眠(新固件 `c9d6a1bd`,用户现场确认休眠黑屏/按键恢复);SD 时钟 20 MHz 实测稳定(固件 `3e47e475`);2026-12-20:范围裁剪/内存预检/loader 菜单释放/RF Spectrum 内部 RAM/NRF24 去选通/21 应用扫测/JS Runner 退出 UAF 修复/80 轮 JS 专项 + 30 min soak 通过(终版 `4fb52f2c`);XPT2046/蜂鸣器/WS2812 待现场确认 |
| **M3 射频与网络** | CC1101 收发/`.sub`/频谱/分析仪;IR 学习/通用库;NRF24 #1;BLE;WiFi(无 PSRAM 裁剪);heap soak | 315/433.92 空口闭环(用现有 C3/DIV 台架);BLE 手机连接;heap 最低水位有记录;重应用限制写入证据 | **进行中(2026-12-19)**:Sub-GHz Princeton 315/433.92 与 C3 YS-RF34DL 双向互测通过;修复 RMT TX payload 内部 RAM;补测 GUI Saved 回放、Frequency Analyzer(315/433.92)、Read RAW 抓取/保存/回放(315)通过;RF Spectrum 已改内部 RAM 条带渲染并通过(2026-12-20);NRF24 #1 probe/频谱通过;Playlist(433+315→C3 id1/21)/Jammer 启停/Bruteforce 菜单通过;Read RAW 433.92 捕获/保存/回放通过(5,052 samples,C3 回放 id=1 433M 5555034B);2026-12-20 round2:wlan 扫描(14 AP)/NRF24 #2↔#3 20/20/USB-Storage 只读挂载/BadUSB HID/U2F INIT+PING/BruteForce PT2262 433M 发射(C3 收 8 帧)通过;2026-12-20 round3(C3 对端):BLE Walk 连接 C3 GATT(3 services)/BLE Spam Apple Popup 空口 27 device ID(172 包, C3 捕获 164 条)/Flipper BLE 串口广播 UUID 0x3080 捕获/wlan STA 连 C3 AP(WPA2, IP 192.168.4.2),并修 BLE OOM 崩溃+controller deinit 泄漏;round4:BadUSB BLE HID(C3 ESP-HID 15 条报告,需关 RPC)/BLE Spam 10 攻击空口捕获/SSID Spam 149 假 SSID/定向 Deauth 1942 帧/Evil Portal DHCP+DNS+GET+POST 捕获,并修 no-PSRAM Evil Portal DMA 堆耗尽(RTCRAM 栈+raw HTTP)/RPC 低堆 guard/SDUP lazy ring;其余协议/IR 空口/BLE 手机配对与串口数据/Smart Deauth/Deauth All/SAE/Handshake/WebFS/OTA 未测 |
| **M4 外设补全** | XPT2046 实机校准/阈值;PN532 I²C 0x24(与 PCF 共 I²C0)/ST25R3916;I²S DAC;1-Wire iButton;RDM6300 UART(只读) | 各模块单独上机证据;未接模块时应用明确不可用,不画假 UI |
| **M5(可选)硬件改造** | ~~原生 USB(GPIO19/20)改线~~(M2 发现已引出到第二 USB-C,无需改线);第二按键;IP5306 电量驱动 | BadUSB/U2F/USB MSC 上机;回滚原片流程保持可用 |

**M1 前必须先做**:用 `firmware-div/scripts/div_backup.py` 整片备份并验证可 `restore`;
新分区表的 bootloader/partition/app 由 `esptool --chip esp32s3 --port /dev/ttyUSB0` 写入;
NVS 位置 0x9000 保持;失败可回原片。

## 6. 主要风险

1. **无 PSRAM**(最高):Flipper32 主要在 8 MB PSRAM 的 T-Embed 上验证;同档无 PSRAM 仅
   Cardputer ADV(且其 SubGHz/NFC/NRF 未硬件验证)、Waveshare C6(内存重应用不可用)。
   M2 实测:BLE 栈占 ~55.8 KiB(默认关、锁屏菜单按需开);SD 动画帧占 1.8–49.5 KiB
   (已限 4 KiB,超出回退内置动画);Sub-GHz 63 个解码器约 17.7 KiB、SubGhzWorker 环形缓冲 16 KiB。
   BLE 开着时不能同时跑 Sub-GHz 等重应用 + USB RPC;`wlan` 已裁剪编入并可做 WiFi 扫描,
   但运行中用 RPC 截屏流时只剩约 6 KB free,重 WiFi 功能仍受限(loader 40 KiB 预检)。
   BLE Walk/Spam 启动前有 64 KiB 内部 RAM 预检(不足明确报错);BLE 停止必须 deinit
   `INITED` 状态的 controller,否则每轮泄漏 ~30 KiB(2026-12-20 round 3 已修)。
   **DMA-capable 内部堆**是更紧的资源:RTCRAM(约 7.5 KiB)不被 WiFi 动态 TX 拷贝使用;
   round 4 将 Evil Portal DNS/HTTP 任务栈放 RTC RAM 并改用 raw-socket HTTP,否则 AP 模式下
   `esp_wifi_internal_tx` 会 `ESP_ERR_NO_MEM`,表现为 DHCP 无回应/TCP body 发不出。
   BLE HID 配对还需约 27 KiB 空闲堆(qFlipper RPC/bridge 活跃时只剩 ~4–6 KiB,会 SMP 超时)。
2. **重分区**:当前 8 MB 表不兼容;写错分区表会变砖(原片备份可救)。
3. **显示/输入新驱动**:ILI9341 初始化与方向、颜色字节序需上机校准;长按 SELECT=Back
   牺牲 Long-Ok;PCF 只有 5 键。
4. **SD 20 MHz**:已从 1 MHz 提到 20 MHz 并实测挂载/读写稳定;其它卡兼容性与与 CC1101/NRF24
   共享 SPI3 的长时间并发争用仍要 soak。
5. **本机已知硬件怪癖**:433.92 MHz 波形保真问题(315 已闭环)、NRF #2 发射弱、
   NRF #3/IR 冲突、无电芯、GPIO0 与 TFT_RST 冲突;DIV V2 有第二个 USB-C 为原生 USB
   (无需改线),BLE 开着时的内存与重应用冲突见 M2 证据。
6. **许可/维护**:Flipper32 是新续作(2026-12-13 起);GPL-3.0;上游移植无官方支持;
   第三方镜像有恶意样本警告;必须自构建或校验 SHA-256。

## 7. 验证口径(后续每步写新证据)

- **Build**:`./build.sh --board esp32div --build-only`;记录 app 大小/分区余量/编译警告。
- **Host**:`python3 -m py_compile build.sh` 不适用;至少检查 `apply.sh` 幂等、`git apply --check`。
- **Device**:每条结论写 `docs/evidence/YYYY-MM-DD-*.md`(Build/Host/Device/Unverified
  四段);不把“编译通过”写成“上机”;不改旧证据文件。
- **诚实**:没有外设就说未实现/不可用;没有实测 433.92 就不写“可回放”。

## 8. 复现

```bash
cd firmware-flipper
./fetch_upstream.sh                      # -> ~/DSH/Dev/flipper32-div @ pin
./apply.sh                               # overlay + patch(幂等)
cd ~/DSH/Dev/flipper32-div
./build.sh --board esp32div --build-only # 需 ESP-IDF v5.4.1
```
