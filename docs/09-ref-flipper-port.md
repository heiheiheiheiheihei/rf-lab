# 09 · Flipper Zero 固件全量移植到 ESP32-DIV V2(方案与 M0 脚手架)

状态:**调研 + M0 板级脚手架 + M1 上机 bring-up(2026-12-19)** · 目标:**尽可能全量吸收 Flipper Zero
的功能与交互** · 落点 `hw/esp32div` 分支(工作分支 `hw/esp32div-flipper`,不含
`master` C3 主线)· 上游基座
`Bacondude117/Flipper32@e420310605410aa951ab03d65a410cc7aedb7277`(**GPL-3.0**,
Sor3nt/Flipper-Zero-ESP32-Port 的活跃续作)

> 本文是**调研 + 实施台账**,不是规格也不是计划;状态/计划仍以 `02-plan.md` 为准。
> 既有边界见 [`07-ref-flipper.md`](07-ref-flipper.md)(静态 Sub-GHz 协议子集)与
> [`05-ref-esp32div.md`](05-ref-esp32div.md)(DIV 硬件分支)。
> M0 脚手架与 M1 上机记录在 [`evidence/2026-12-19-flipper-port-m0.md`](evidence/2026-12-19-flipper-port-m0.md)、
> [`evidence/2026-12-19-flipper-port-m1-bringup.md`](evidence/2026-12-19-flipper-port-m1-bringup.md);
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
   - 硬件做不到:原生 USB HID/U2F/USB MSC/qFlipper(DIV USB-C 接 CP2102)、完整 125 kHz
     RFID 模拟/写卡、Flipper Enclave 加密 keystore、无 PSRAM 下的重应用(Doom/Wolf3D/
     部分 WiFi 抓包)。
5. **许可**:`hw/esp32div` 已批准分支内直接复用 GPL-3.0;私有自用可行,公开分发前整分支
   需满足 GPL-3.0 并处理既有 RF24 × arduinoFFT 冲突。`master` C3 仍保持清洁室。
6. **与现有 `firmware-div` 的关系**:两套固件(Arduino core 2.0.17 + TFT_eSPI + 49 描述符
   /BLE-only vs ESP-IDF 5.4.1 + Furi)不能同 bin 合并。本方案把 Flipper 固件作为 DIV 的
   Flipper 模式/第二固件先独立推进;`firmware-div` 保留作回滚与 LEGACY,不删除。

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
| 显示 | ILI9341 240×320 SPI:SCK36/MOSI35/MISO37/CS17/DC16/RST=0/BL7;stock `TFT_ROTATION=2`(竖屏) | `BOARD_DISPLAY_ILI9341`;横屏 320×240(swap_xy)、`esp_lcd_panel_ili9341.c` | ✅ 新增驱动;128×64 UI 等比例放大到 312×156 居中 |
| 输入 | PCF8574 @0x20(I²C SDA8/SCL9):LEFT=bit3, RIGHT=bit4, DOWN=bit5, SELECT=bit6, UP=bit7, 低有效;五键 20/20 通过 | `targets/esp32div/target_input.c`:轮询 PCF;`BOARD_INPUT_DPAD 1` | ✅;⚠️ **无 BACK 键**,长按 SELECT 发 Short-Back(代价:无 Long-Ok) |
| 触摸 | XPT2046 与 TFT 共 SPI,CS18,无 IRQ;校准通过 | `BOARD_TOUCH_XPT2046 1`;`target_input.c` 内 SPI2 设备+手动 CS+手势(滑动=方向/点击=OK/长按=Back) | ✅ 驱动已写并编译通过;⚠️ 原始轴方向/阈值待上机校准 |
| SD | SPI3:SCK12/MISO13/MOSI11/CS10/CD38;4 MHz 挂载失败、**1 MHz 成功** | `BOARD_SD_BUS_NOT_SHARED`、`BOARD_SD_SPI_HOST SPI3_HOST`、`BOARD_SD_SPI_FREQ_KHZ 1000` | ⚠️ 能用但慢;启动/读 `sdcard.zip` 需实测 |
| CC1101 | SPI 12/13/11,CS5,GDO0=6,GDO2=3;无频段切换脚;315 通、433.92 时序待查 | `BOARD_PIN_CC1101_*`、`BOARD_SUBGHZ_SPI_HOST SPI3_HOST`(M0 补丁) | ✅共用 SPI3;⚠️ 433.92 保真需上机 |
| NRF24 | 3 模块:#1 CE15/CSN4;#2 CE47/CSN48(TX 弱,GPS 冲突);#3 CE14/CSN21(**与 IR 14/21 冲突**) | 仅启用 #1 | ⚠️ 单模块;3 路并发能力不在 Flipper 移植内 |
| IR | TX14/RX21,RMT 实测收发通过 | `BOARD_PIN_IR_TX 14`、`BOARD_PIN_IR_RX 21` | ✅(与 NRF#3 互斥) |
| WS2812 | GPIO1 ×1 | `BOARD_PIN_WS2812_DATA 1`、count 1 | ✅ |
| 电源/电池 | IP5306;`BATTERY_ADC_PIN=-1`;R1 确认**无电芯** | 电源桩:`BQ27220_ADDR=0x00`,无 ADC | ⚠️ 无电量显示/IP5306 未驱动 |
| 音频 | 无 I²S codec/扬声器;GPIO2 无源蜂鸣器(与可选电池 ADC 共用) | `BOARD_HAS_SPEAKER 0`;`BOARD_HAS_BUZZER 1` / `BOARD_PIN_BUZZER 2`(patch 泛化 speaker 蜂鸣器分支) | ✅ 提示音/按键音;媒体 PCM 仍需外接 I²S DAC(M4) |
| NFC / 125k / iButton | 官方 shield 无 | `BOARD_HAS_NFC/RFID 0` | ⬜ 外接 PN532/ST25R3916、RDM6300、1-Wire 触点(M4) |
| USB | CP2102 串口桥(`/dev/ttyUSB0`);stock BadUSB 走 BLE HID | UART0 控制台;TinyUSB 仅编译 | ❌ 原生 USB HID/U2F/USB MSC/qFlipper 需改线(M5 可选) |
| 重启按钮 | GPIO0 是 TFT_RST(stock `TFT_RST=0`),非物理按键 | `BOARD_PIN_BUTTON_BOOT 0` 仅占位 | ⚠️ 深睡唤醒/关机路径待解 |

## 4. M0/M1 已落地(2026-12-19 编译并上机)

全部在 `firmware-flipper/`(M1 新增串口 SD 上传与无 PSRAM 内存裁剪):

| 文件 | 内容 |
|---|---|
| `fetch_upstream.sh` | 按 pin 拉取 Flipper32 到仓库外沙箱(默认 `~/DSH/Dev/flipper32-div`) |
| `apply.sh` | 校验 pin 后复制 overlay + 幂等应用 patch |
| `overlay/components/furi_hal/boards/board_esp32div.h` | §3 的引脚/能力表;`BOARD_INPUT_DPAD 1`;无 PSRAM/无电池/无 NFC 标记 |
| `overlay/components/furi_hal/esp_lcd_panel_ili9341.{c,h}` | ILI9341 `esp_lcd_panel_t` 实现(TFT_eSPI/Adafruit 标准初始化序列) |
| `overlay/targets/esp32div/target_input.c` | PCF8574 轮询、20 ms 级去抖、Press/Long/Repeat/Short/Release;长按 SELECT → Back;启动时已按住键忽略;XPT2046 滑动/点击/长按手势(共享 TFT SPI2,持全局总线锁) |
| `overlay/sdkconfig.defaults.esp32div` | 16 MB、双 OTA 16 MB 表、SPIRAM=n、UART0/CP2102 控制台、WiFi/LWIP/Bluedroid 收紧(无 PSRAM) |
| `overlay/components/furi_hal/esp32div_sd_upload.{c,h}` | 460800 串口 SD 上传任务(`SDUP` 触发,raw-DEFLATE 4 KiB 块 + ROM tinfl,NACK 重发;无原生 USB OTG 的补偿工具) |
| `patches/0001-esp32div-board.patch` | `furi_hal_display.c`(ILI9341 分支 + stripe 宏 + LCD MISO)、`CMakeLists.txt`、`furi_hal_spi.c`(让 `BOARD_SUBGHZ_SPI_HOST` 生效)、`furi_hal_speaker.c`(蜂鸣器分支泛化)、`build.sh`、`winbuild.py`、`fam_config.py`(排除 NFC 与无 PSRAM 板的 `wlan`/`streaming`)、`wifi/wlan_hal.c` 弱桩、`main/CMakeLists.txt`+`main/app_main.c`(启动 `SdUpload`) |
| `build_div.sh` | 检查 IDF v5.4.1、调用 fetch/apply、构建并校验产物/槽上限、打印 sha256 |
| `flash_div.py` + `tests/test_flash_div.py` | 备份/校验/恢复/全量烧录闸门:16 MiB 备份+sha256、app/bootloader/分区表校验、写 `0x0/0x8000/0x10000` + `ota_data_initial.bin`(或擦 otadata);10 个主机测试 |
| `upload_sd.py` | 主机端串口 SD 上传:按 zip 文件树写 `/ext`、CRC32/size 校验、`--only/--exclude/--no-reset`、断点 QUERY 跳过 |

**已上机(2026-12-19,ESP32-DIV V2 `/dev/ttyUSB0`)**:

- **Build PASS**:IDF v5.4.1;`furi_esp32.bin` **2,611,264 B = 41% / 0x5F0000 槽**;
  无 PSRAM 裁剪后静态 `.dram0.bss` 67,448 B / `.dram0.data` 27,332 B / `.iram0.text` 96,667 B,
  `heap_init` 217+21+32+7 KiB;空闲 heap 54–63 KiB/maxblock ≥31,744 B(含上传任务 8 KB UART ring)。
- **备份/烧录**:16 MiB 原片备份 sha256 `81ac3a9f…256d` + `verify_flash` 通过;`flash-full` 重分区
  (16 MB 双 OTA)+ 写 app/otadata + verify 通过;NVS 未擦。
- **启动**:到 `All services started`(~3.0 s)无 panic;显示初始化 / PCF8574 / SD 1 MHz 挂载 /
  BLE 广播(`BLE App started OK`,`started=1`,`BtSrv ready enabled=1`)均出现在日志;此前
  BLE `Malloc failed` 与 `/int` 保存错误在内存裁剪后消失。
- **串口 SD 上传**:460800 实测小批量/1 MiB 文件 CRC 校验通过;整棵 `sdcard.zip` 结果见 M1 证据。
- **未验**:屏幕目视/方向/颜色/帧率、PCF 五键与长按 SELECT=Back 手感、XPT2046 方向/阈值、
  蜂鸣器/WS2812、SD 资产驱动 UI、CC1101/IR/NRF24 射频、BLE 主机连接、外部 `.fap`/mJS、
  NFC/I²S/iButton/RDM6300(硬件缺口)、GPL/第三方 Notice 全量清理。

## 5. 路线与门禁(按 gate,不以日历)

| 阶段 | 内容 | 退出条件(gate) |
|---|---|---|
| **M0 脚手架** | 本文 + `firmware-flipper/` 文件 | 文件可被 `apply.sh` 幂等应用到 pin checkout(2026-12-19 沙箱 apply + IDF 5.4.1 构建通过;见 M0/M1 证据) |
| **M1 能开机** | 装 IDF 5.4.1;编译 `esp32div`;整片备份→重分区→烧录;串口启动日志;ILI9341 出图(**进行中 2026-12-19**:已开机到全部服务/BLE/SD 挂载/串口上传;待屏幕目视+按键) | build 通过;app < 槽;启动无 panic;屏幕显示 Flipper Desktop;按键移动菜单;SD 1 MHz 挂载成功 |
| **M2 交互完整** | 显示方向/颜色/帧率;Back 映射可用性(长按 SELECT);WS2812;设置持久化(SD);Flipper 内置应用与 `sdcard.zip` 资产 | Flipper 桌面/设置/文件浏览器/SubGHz/IR 可达;PCF 五键+长按返回无卡键;连续 30 min 不崩 |
| **M3 射频与网络** | CC1101 收发/`.sub`/频谱/分析仪;IR 学习/通用库;NRF24 #1;BLE;WiFi(无 PSRAM 裁剪);heap soak | 315/433.92 空口闭环(用现有 C3/DIV 台架);BLE 手机连接;heap 最低水位有记录;重应用限制写入证据 |
| **M4 外设补全** | XPT2046 实机校准/阈值;PN532 I²C 0x24(与 PCF 共 I²C0)/ST25R3916;I²S DAC;1-Wire iButton;RDM6300 UART(只读) | 各模块单独上机证据;未接模块时应用明确不可用,不画假 UI |
| **M5(可选)硬件改造** | 原生 USB(GPIO19/20)改线到 USB-C;或第二按键;IP5306 电量驱动 | 改线后 BadUSB/U2F/USB MSC/qFlipper 上机;回滚原片流程保持可用 |

**M1 前必须先做**:用 `firmware-div/scripts/div_backup.py` 整片备份并验证可 `restore`;
新分区表的 bootloader/partition/app 由 `esptool --chip esp32s3 --port /dev/ttyUSB0` 写入;
NVS 位置 0x9000 保持;失败可回原片。

## 6. 主要风险

1. **无 PSRAM**(最高):Flipper32 主要在 8 MB PSRAM 的 T-Embed 上验证;同档无 PSRAM 仅
   Cardputer ADV(且其 SubGHz/NFC/NRF 未硬件验证)、Waveshare C6(内存重应用不可用)。
   DIV 必须实测 SubGHz + BLE + WiFi 同时/切换时的 heap;可能需裁剪 WiFi 工具或默认关闭
   BLE 广播。
2. **重分区**:当前 8 MB 表不兼容;写错分区表会变砖(原片备份可救)。
3. **显示/输入新驱动**:ILI9341 初始化与方向、颜色字节序需上机校准;长按 SELECT=Back
   牺牲 Long-Ok;PCF 只有 5 键。
4. **SD 1 MHz**:启动/加载资源慢;与 CC1101/NRF24 共享 SPI3 的总线争用要 soak。
5. **本机已知硬件怪癖**:433.92 MHz 波形保真问题(315 已闭环)、NRF #2 发射弱、
   NRF #3/IR 冲突、无电芯、无原生 USB、GPIO0 与 TFT_RST 冲突。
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
