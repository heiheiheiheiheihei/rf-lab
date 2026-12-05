# firmware-div — ESP32-DIV V2.0 固件分支

状态:**R2 构建基线通过(2026-12-05)** · 上游源码 vendored · **Device 未验证**:
本机无串口设备,R1 体检未开始;构建数字不代表上机

> 这不是独立产品,是 RF-Lab 的 `hw/esp32div` 分支固件;C3 主线与 `firmware/` 不受影响。
> 方案与边界见 [`../docs/05-ref-esp32div.md`](../docs/05-ref-esp32div.md),计划见
> [`../docs/02-plan.md`](../docs/02-plan.md) §5.7。R1 体检完成前不写桥接/TFT 外壳代码。

## 1. 上游来源(可复现)

| 项 | 值 |
|---|---|
| 仓库 | `https://github.com/cifertech/ESP32-DIV` |
| 版本 | **v1.7.2**(2026-08-06 Release) |
| tag / commit | `v1.7.2` / `3e6305710fa0143da8bfd6419293e1af14e7a0eb` |
| tarball | `https://codeload.github.com/cifertech/ESP32-DIV/tar.gz/refs/tags/v1.7.2` |
| sha256 | `42017528b6f501ff3fbc3675b31da8bf5d7522d36409c480c921c96814096bb8` |
| 抓取日期 | 2026-12-05 |
| 许可 | MIT,见 [`LICENSE-ESP32-DIV.txt`](LICENSE-ESP32-DIV.txt) |

只复制了 `ESP32-DIV/` 下的 `.ino/.cpp/.h`(跳过 `Touchscreen.h.bak`);`src/` 未改。
TFT_eSPI 配置用 `platformio.ini` 的 build flags 复现上游 `Libraries/User_Setup v2.h`;
SmartRC-CC1101 驱动按上游 zip vendored 到 `lib/SmartRC-CC1101-Driver-Lib/`(2.5.7,MIT),
仅做了一处兼容改名(见 §4)。

## 2. 本目录

| 路径 | 作用 |
|---|---|
| `src/` | 上游 v1.7.2 源码(未改);后续 `console/`/`ui_kit/`/`services/` 也放这里 |
| `lib/SmartRC-CC1101-Driver-Lib/` | 上游随附驱动(仅 `spi` 改名,见 `patches/`) |
| `patches/0001-smartrc-rename-spi.patch` | 与 TFT_eSPI `SPIClass spi` 重名的兼容补丁 |
| `platformio.ini` | `env:div`;锁 `espressif32@7.1.3`(Arduino core 2.0.17)与依赖版本 |
| `partitions-div.csv` | **设备实测 8 MB 布局**(nvs/otadata/app0/app1/spiffs/coredump) |
| `THIRD_PARTY_NOTICES.md` | 依赖许可与**已知冲突** |

## 3. 构建(已在本机通过,非上机)

```bash
export PATH="$HOME/.platformio/penv/bin:$PATH"
cd firmware-div
python3 scripts/check_partitions.py
pio run -t clean -e div
pio run -e div
python3 scripts/check_size.py
```

实测(2026-12-05,clean build 110.30 s,8 MB 表):

| 项 | 值 |
|---|---|
| RAM | 135,680 / 327,680 B = **41.4%** |
| Flash | 1,802,961 / **3,342,336 B** = **53.9%** |
| firmware.bin | 1,803,328 B |
| sha256 | `c7f76322becf49b8a6774e98e35ceead4306a30ff898262fd850f978f13e4744` |
| 体积门 | `scripts/check_size.py` 1,803,328 / 3,342,336 = **54.0%**,上限 70% |

增量与 clean 构建 sha256 相同;分区表由 `scripts/check_partitions.py` 在 `buildprog` 前校验。
**8 MB 表 app 槽 3,264 KB,当前余 1,539,375 B(~1503 KiB)**,比 4 MB 表的 158.9 KiB 宽裕;
全量 + 三端(+110–180 KB)先放得下,但 2×4 MB app + 8 MB data 的重分区仍是 R5 前的可选项。
完整记录见 [`../docs/evidence/2026-12-05-div-v2-bringup.md`](../docs/evidence/2026-12-05-div-v2-bringup.md)。

**为什么不用已装的 core 3.x:** 上游 v1.7.2 是用 Arduino core 2.0.17 / IDF 4.4.5 编的
(上游 `Libraries/platform.txt` 的 `IDF_VER=v4.4.5`;map 里的 `NimBLE_Arduino-1.4.2`),
源码还用了 `ledcSetup`/`ledcAttachPin`、`esp_event_loop.h`、`esp_bt.h` 这些 core 3.x 已删除/
不兼容的接口。本机 pioarduino `espressif32@55.03.312` 是 core 3.3.12,编不了上游。
R2 基线锁 `espressif32@7.1.3`(core 2.0.17);升级 core 3.x 是单独移植,不是 R2。

## 4. 为链接通过做的两处改动

1. **`-Wl,--allow-multiple-definition`**:上游 `wifi.cpp` 覆盖 IDF 的
   `ieee80211_raw_frame_sanity_check()`;Arduino core 2.0.17 的 esp32s3 链接行带
   `-zmuldefs`,PlatformIO 不传,所以显式补等价选项。
2. **SmartRC `bool spi` → `bool smartrc_spi_mode`**:与 TFT_eSPI 的 `SPIClass spi` 全局
   重名;上游靠 `-zmuldefs` 掩盖,实际可能写坏 SPI 对象。补丁在 `patches/`。

## 5. 还没做

- 未改上游 `src/`;未做 TFT 重皮/桥接/描述符。
- 已对齐设备 **8 MB 表**(app0/app1 各 3,264 KB);`0x800000` 后的 8 MB 未分配;未做 2×4 MB app 重分区;CI 已加 `.github/workflows/div.yml`(未推送/未跑,只构建不烧写)。
- 未烧录、未上机;R1 备份/回滚/体检全部待做(本机 `/dev/ttyUSB*` 不存在)。
- 许可冲突未解决(RF24 GPL-2.0-only × arduinoFFT GPL-3.0),公开 Release 前必须处理。
