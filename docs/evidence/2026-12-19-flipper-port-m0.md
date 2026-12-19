# 2026-12-19 · Flipper 移植 M0 脚手架(未上机)

关联:[`../09-ref-flipper-port.md`](../09-ref-flipper-port.md) ·
[`../../firmware-flipper/README.md`](../../firmware-flipper/README.md) ·
[`../02-plan.md`](../02-plan.md) §5.10

状态:**`Build PASS(ESP-IDF 5.4.1 完整构建/链接)`** · `Host PASS(10 tests)` · **Device 未做**

## Build

**完整构建 PASS(ESP-IDF v5.4.1)。** 环境:

- ESP-IDF **v5.4.1** 官方 release 源码归档(解压到 `~/esp/esp-idf-v5.4.1`;
  `components/wpa_supplicant/esp_supplicant/src/esp_wps.c` sha256 =
  `bd8a19e9…fa82`,与上游 WIFITE 适配器期望一致);
- 工具链用本机 PlatformIO `toolchain-xtensa-esp-elf` 14.2.0_20260121
  (IDF 5.4.1 期望 `esp-14.2.0_20241119`;`IDF_MAINTAINER=1` 放行版本检查);
- Python 复用 `~/.espressif/python_env/idf5.5_py3.14_env` + `IDF_PYTHON_CHECK_CONSTRAINTS=0`
  (v5.4 constraints 文件未生成);`ESP_ROM_ELF_DIR` 指向已有 `esp-rom-elfs/20240305`。

命令(等价于 `firmware-flipper/build_div.sh` 内部调用):

```bash
cd <Flipper32 pin checkout>
idf.py -B build_div_541 -DFLIPPER_BOARD=esp32div   -DSDKCONFIG=build_div_541/sdkconfig   -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.esp32div"   set-target esp32s3 build
```

产物:

| 项 | 值 |
|---|---|
| `furi_esp32.bin` | **3,080,736 B(0x2F0220)= 49.5% / 0x5F0000 槽**(51% 空余) |
| sha256 | `535b0f62bc96dfd78651a3e341dfb49e51f910e8416dd4d56b326f69484b5a7c`(2026-12-19 第二次构建;含 IDF app_desc 编译时间,首次构建 `b8c836b0…` 不同属正常) |
| `bootloader.bin` | 20,848 B(0x5170;0x2e90 = 36% free) |
| `partition_table.bin` | 3,072 B(0xC00);解析 = nvs 0x9000/0x6000、phy_init 0xF000/0x1000、ota_0 0x10000/0x5F0000、ota_1 0x600000/0x5F0000、otadata 0xBF0000/0x2000、coredump、u2fkeys |
| `esptool image_info` | checksum 97 valid;validation hash valid;6 segments |
| `idf.py size` | Flash Code 2,237,286 B + Flash Data 686,252 B;**DIRAM 338,999 / 341,760 B = 99.19%(remain 2,761 B)**;IRAM 16,383 / 16,384 B |
| 目标对象 | `esp_lcd_panel_ili9341.c.obj`、`furi_hal_display.c.obj`、`furi_hal_spi.c.obj`、`furi_hal_speaker.c.obj`、`target_input.c.obj` 全部链接进镜像 |

⚠️ `idf.py size` 的 DIRAM 静态占用逼近上限(与 Cardputer ADV 无 PSRAM 配置同源),
运行时实际 heap 水位必须上机测量(见 Unverified);若不足需裁剪 BLE/WiFi 功能或缩缓冲。
此前用 IDF 5.5.3 代偿检查的记录保留在历史中:它只能证明目标对象可编译,不能替代上述 5.4.1 构建。

## Host

```bash
python3 -m unittest discover -s firmware-flipper/tests -p 'test_*.py' -v
# Ran 10 tests ... OK
bash -n firmware-flipper/apply.sh firmware-flipper/fetch_upstream.sh firmware-flipper/build_div.sh
# OK; apply.sh 在 pin checkout 上首次应用/重复执行幂等
# flash_div.py flash-full --dry-run 用真实产物 + 稀疏 16 MiB 假备份:
#   自动识别 ota_data_initial.bin,生成
#   esptool write_flash 0x0 bootloader 0x8000 table 0x10000 app 0xbf0000 ota_data
#   + verify_flash 0x10000 app;DRY-RUN 不写片
```

覆盖:`parse_table`/识别 DIV 8MB 表与 Flipper 16MB OTA 表、拒收旧 0x330000 槽、
app/bootloader/分区表校验、16 MiB 备份 sha256 校验、flash 命令顺序与 otadata 擦除、
dry-run 必须持有效备份。

## Device

**未做**。未接设备、未备份/重分区/烧录。

## Unverified

- 运行时 heap 水位(DIRAM 静态 99.19%,可能启动/重应用即 OOM);启动日志、panic、stack canary。
- ILI9341 初始化、方向(`SWAP_XY/MIRROR`)、颜色字节序与帧率。
- 蜂鸣器 GPIO2 是否实际发声;与电池 ADC 共脚假设。
- PCF8574 读键、长按 SELECT→Back 的实际手感与 Long-Ok 取舍。
- XPT2046 手势:原始轴方向(`BOARD_TOUCH_SWAP_XY/INVERT_*`)、滑动阈值 350、点击/长按判定、
  Z 阈值 300 与共享 SPI2 争用均未上机校。
- SD 1 MHz 挂载与共享 SPI3 争用;CC1101 315/433.92;IR;NRF24 #1;BLE/WiFi heap。
- 原片备份/恢复与 16 MB 分区表实机烧录(`flash_div.py` 仅 dry-run/主机测试)。
