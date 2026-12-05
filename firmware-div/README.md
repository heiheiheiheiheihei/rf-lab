# firmware-div — ESP32-DIV V2.0 固件分支

状态:**R2 构建基线通过 + `env:div` 上机启动 PASS(2026-12-05)** · 上游源码 vendored ·
**首个 TFT shell preview `0.8.0-div.1` 已上机**;R1 已 GO(无电芯、NRF 三路在位)
(`battery=unsupported`)、SD 1 MHz 挂载;构建数字不等于整机 UI 验证

> 这不是独立产品,是 RF-Lab 的 `hw/esp32div` 分支固件;C3 主线与 `firmware/` 不受影响。
> 方案与边界见 [`../docs/05-ref-esp32div.md`](../docs/05-ref-esp32div.md),计划见
> [`../docs/02-plan.md`](../docs/02-plan.md) §5.7。桥接/TFT 外壳代码待 R3 规格评审通过后再写。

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
| `src/` | 上游 v1.7.2 源码 + V2 适配补丁(`patches/0002`/`0003`);后续 `console/`/`ui_kit/`/`services/` 也放这里 |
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

实测(2026-12-05,clean build 142.71 s,8 MB 表 + V2/SD 补丁):

| 项 | 值 |
|---|---|
| RAM | 135,680 / 327,680 B = **41.4%** |
| Flash | 1,800,912 / **3,342,336 B** = **53.9%** |
| firmware.bin | 1,800,912 B |
| sha256 | `7d1deea5e8a4ce61e40e116246d3ab9b3229758963040d2c53f1beb4ae421687` |
| 体积门 | `scripts/check_size.py` 1,800,912 / 3,342,336 = **53.9%**,上限 70% |

增量与 clean 构建 sha256 相同;分区表由 `scripts/check_partitions.py` 在 `buildprog` 前校验。
**8 MB 表 app 槽 3,264 KB,当前余 1,541,424 B(~1505 KiB)**;全量 + 三端(+110–180 KB)
先放得下,2×4 MB app + 8 MB data 的重分区仍是 R5 前的可选项。
完整记录见 [`../docs/evidence/2026-12-05-div-v2-bringup.md`](../docs/evidence/2026-12-05-div-v2-bringup.md)。

### 3.1 备份 / 恢复 / 预检(需设备)

16 MB 整片备份是任何烧写的前置;脚本只接受 ESP32-S3 + 16 MB + 设备实测 8 MB 表,
默认端口 `/dev/ttyUSB0`(C3 的 `/dev/ttyACM0` 会被拒绝)。

```bash
python3 scripts/div_backup.py preflight --port /dev/ttyUSB0
python3 scripts/div_backup.py backup --port /dev/ttyUSB0 \
  --out /home/myf/DSH/Dev/div-backups/div-v2-$(date +%F).bin
python3 scripts/div_backup.py verify --port /dev/ttyUSB0 \
  /home/myf/DSH/Dev/div-backups/div-v2-2026-12-05.bin
python3 scripts/div_backup.py restore --port /dev/ttyUSB0 \
  /home/myf/DSH/Dev/div-backups/div-v2-2026-12-05.bin --dry-run
# 去掉 --dry-run 才真正写回
```

`backup` 会写同名 `.sha256`、回读校验;`restore` 要求 16 MiB + sha 匹配 + 回读校验。

烧 `env:div` 只写 app0 + 擦 otadata,不碰 bootloader/分区表/NVS;同样要求 preflight
通过 + 备份 `.sha256` 匹配。先 dry-run 看命令:

```bash
python3 scripts/div_flash.py flash-app --port /dev/ttyUSB0 \
  --bin .pio/build/div/firmware.bin \
  --backup /home/myf/DSH/Dev/div-backups/div-v2-pre-r2-2026-12-05.bin \
  --dry-run
```

去掉 `--dry-run` 才会写;**写前确认 R1 gate / 设备归属**,写后可用 `div_backup.py restore` 回原片。
备份放在仓库外,不要提交。主机解析测试(无设备):

```bash
python3 -m unittest discover -s scripts -p 'test_*.py' -v
```

**为什么不用已装的 core 3.x:** 上游 v1.7.2 是用 Arduino core 2.0.17 / IDF 4.4.5 编的
(上游 `Libraries/platform.txt` 的 `IDF_VER=v4.4.5`;map 里的 `NimBLE_Arduino-1.4.2`),
源码还用了 `ledcSetup`/`ledcAttachPin`、`esp_event_loop.h`、`esp_bt.h` 这些 core 3.x 已删除/
不兼容的接口。本机 pioarduino `espressif32@55.03.312` 是 core 3.3.12,编不了上游。
R2 基线锁 `espressif32@7.1.3`(core 2.0.17);升级 core 3.x 是单独移植,不是 R2。

## 4. 为链接/运行通过做的三处改动

1. **`-Wl,--allow-multiple-definition`**:上游 `wifi.cpp` 覆盖 IDF 的
   `ieee80211_raw_frame_sanity_check()`;Arduino core 2.0.17 的 esp32s3 链接行带
   `-zmuldefs`,PlatformIO 不传,所以显式补等价选项。
2. **SmartRC `bool spi` → `bool smartrc_spi_mode`**:与 TFT_eSPI 的 `SPIClass spi` 全局
   重名;上游靠 `-zmuldefs` 掩盖,实际可能写坏 SPI 对象。补丁在 `patches/`。
3. **V2 启动崩溃修复**:`BATTERY_ADC_PIN=-1` 时仍 `analogRead(-1)`,且 `statusBar` 任务栈
   2048 B 太小;首次 `env:div` 上机在 `[boot] ready` 后 stack canary panic。无 ADC 时返回 0,
   栈 2048→4096;补丁 `patches/0002-v2-battery-statusbar.patch`。
4. **SD 1 MHz 首挂**:V2 共享 SPI 在 4 MHz 下挂载失败(探针 1 MHz 成功);`sdMountChipSelect()`
   先拉高 CC1101/触摸/nRF CS,1 MHz 首挂,失败回退 4 MHz;补丁
   `patches/0003-sd-1mhz-retry.patch`。

## 5. 还没做

- 除 `patches/0002`/`0003` 的 V2 启动/SD 修复外,未改上游 `src/`;未做 TFT 重皮/桥接/描述符。
- 已对齐设备 **8 MB 表**(app0/app1 各 3,264 KB);`0x800000` 后的 8 MB 未分配;未做 2×4 MB app 重分区;CI `.github/workflows/div.yml` 已推送并 **PASS**(run 47525438290,只构建不烧写)。
- R1 全部 **PASS 或 N/A**(2026-12-05 21:30,evidence §1.10–§1.14):**R1-9=N/A(无电芯)**;
  NRF 三路在位(#2 发射弱);SD 1 MHz 挂载(补丁 0003);R1 gate = **GO(有条件)**。
- **`env:div` 已上机启动通过**(补丁后 `[boot] ready`,无 panic);已恢复 `v1.9.1` 原片并 verify。
- 许可冲突未解决(RF24 GPL-2.0-only × arduinoFFT GPL-3.0),公开 Release 前必须处理。
