# firmware-div — ESP32-DIV V2.0 固件分支

状态:**BLE-only + TFT(0.8.0-div.15,2026-12-13 手机 BLE 上机验收)** · 上游 v1.7.2 源码 vendored ·
BLE JSON 控制台 + 12 个服务工具 + TFT 通用/6 个专用面板 + 49 条描述符;
R1 已 GO(无电芯、NRF 三路在位,`battery=unsupported`)、SD 1 MHz 挂载;
**AP/STA、HTTP/SSE、内置 Web 已于 div.14 删除(ADR-004)**;固件更新只走 USB。
手机(realme RMX3706 / Android 16)已上机:扫描→连接→PIN→49 工具→state→cmd→STOP 14/14,
120 s 长连无错误;空口回放/IR 发射仍未闭环,见
[`../docs/evidence/2026-12-13-div-phone-ble.md`](../docs/evidence/2026-12-13-div-phone-ble.md)、
[`../docs/evidence/2026-12-13-div-delivery.md`](../docs/evidence/2026-12-13-div-delivery.md)、
[`../docs/evidence/2026-12-06-div-mvp1.md`](../docs/evidence/2026-12-06-div-mvp1.md)

> 这不是独立产品,是 RF-Lab 的 `hw/esp32div` 分支固件;C3 主线与 `firmware/` 不受影响。
> 方案与边界见 [`../docs/05-ref-esp32div.md`](../docs/05-ref-esp32div.md),契约见
> [`../docs/06-div-ui-contract.md`](../docs/06-div-ui-contract.md),计划见
> [`../docs/02-plan.md`](../docs/02-plan.md) §5.9。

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
| `src/` | 上游 v1.7.2 源码 + V2 适配补丁 + DIV 增量(下列) |
| `src/div_core.*` | 49 描述符注册表、JSON 信封、cmd 校验、LED/事件(纯 C++,可主机测试) |
| `src/div_rt.*` | caps/state/事件环、资源组(radio/spi/ir)、SD 在线状态、控制台 tick |
| `src/div_services.*` + `div_svc_*.cpp` | 服务派发与 12 个工具实现(wifi/ble/nrf/subghz/ir/sys) |
| `src/ui_shell.*` + `ui_tool.*` | TFT 外壳与通用/专用面板(ARM/confirm、STOP、LEGACY 交接) |
| `src/div_debug.*` | 串口测试钩子:`UI …` / `BLE INFO` / `SUBGHZ …`(含 `DECODE`/`FSUB`/`SUBLOAD`) |
| `tools/` | `tools.json`(注册表源)、`gen_tools_header.py`、契约测试、`div_host_test.sh`、`div_ui.py` |
| `scripts/div_version.py` | 构建前注入 `DIV_BUILD`(git SHA)与 `DIV_UI` |
| `lib/SmartRC-CC1101-Driver-Lib/` | 上游随附驱动(仅 `spi` 改名,见 `patches/`) |
| `lib/flipper_subghz/` | Flipper Zero GPL-3.0 Sub-GHz 协议子集(33 静态协议 + `.sub` + 兼容层;见其 README/NOTICE) |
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
| RAM | 199,488 / 327,680 B = **60.9%** |
| Flash | 1,967,613 / **3,342,336 B** = **58.9%** |
| firmware.bin | 1,967,984 B |
| sha256 | `bdc1ed6c07f61eae215f7277f3ce75c3e1032e821cb263c8d1042636ecfdaee5` |
| 体积门 | `scripts/check_size.py` 1,967,984 / 3,342,336 = **58.9%**,上限 70% |

增量与 clean 构建 sha256 相同;分区表由 `scripts/check_partitions.py` 在 `buildprog` 前校验。
**8 MB 表 app 槽 3,264 KB,当前余 1,392,752 B(~1360 KiB)**;全量 + 三端(+110–180 KB)
先放得下,2×4 MB app + 8 MB data 的重分区仍是后续可选项。
完整记录见 [`../docs/evidence/2026-12-05-div-v2-bringup.md`](../docs/evidence/2026-12-05-div-v2-bringup.md)。

### 3.1 备份 / 恢复 / 预检(需设备)

16 MB 整片备份是任何烧写的前置;脚本只接受 ESP32-S3 + 16 MB + 设备实测 8 MB 表,
默认端口 `/dev/ttyUSB0`(C3 的 `/dev/ttyACM0` 会被拒绝)。

```bash
python3 scripts/div_backup.py preflight --port /dev/ttyUSB0
python3 scripts/div_backup.py backup --port /dev/ttyUSB0 \
  --out /home/myf/DSH/Dev/rf-lab/div-backups/div-v2-$(date +%F).bin
python3 scripts/div_backup.py verify --port /dev/ttyUSB0 \
  /home/myf/DSH/Dev/rf-lab/div-backups/div-v2-2026-12-05.bin
python3 scripts/div_backup.py restore --port /dev/ttyUSB0 \
  /home/myf/DSH/Dev/rf-lab/div-backups/div-v2-2026-12-05.bin --dry-run
# 去掉 --dry-run 才真正写回
```

`backup` 会写同名 `.sha256`、回读校验;`restore` 要求 16 MiB + sha 匹配 + 回读校验。

烧 `env:div` 只写 app0 + 擦 otadata,不碰 bootloader/分区表/NVS;同样要求 preflight
通过 + 备份 `.sha256` 匹配。先 dry-run 看命令:

```bash
python3 scripts/div_flash.py flash-app --port /dev/ttyUSB0 \
  --bin .pio/build/div/firmware.bin \
  --backup /home/myf/DSH/Dev/rf-lab/div-backups/div-v2-pre-r2-2026-12-05.bin \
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

## 5. MVP-1 控制台:Ble-only(2026-12-12)

> **v2.0 变更**:取消 AP/STA、HTTP/SSE 与设备内置 Web(ADR-004)。外部控制只剩 BLE,
> 广播名 `RF-Lab-DIV`;Android/Watch 通过 BLE JSON 行协议控制。TFT 仍是本地主界面。

| 入口 | 说明 |
|---|---|
| BLE GATT | service `5a3d0001-…`;RX `…0002`(write)、TX `…0003`(notify);PIN `1234` |
| `hello` | 订阅 TX 后首行;`tools_meta` 49 条,完整描述符用 `get tools` 分页 |
| `state` | 1 Hz 行通知 |
| `cmd` | JSON 行写入;`ack` 通知;ARM/confirm 与资源组 BUSY 语义不变 |
| USB 串口 | 仅烧录/救援;`div_flash.py` 是唯一固件更新路径 |

串口测试钩子(115200):`UI INFO|PING|HOME|TOOL <id>|KEY …|TAP x y|SNAP`、`BLE INFO`、
`SUBGHZ EDGES|TXTEST`;客户端 `tools/div_ui.py`。

真机验收(需要手机 debug APK + 板子,脚本自己用 adb/CDP 驱动 WebView):

```bash
python3 tools/div_ble_check.py --soak 120 --screens /tmp/div-shots
```

主机守门:

```bash
./tools/div_host_test.sh                # 契约 + ASan div_core 表遍历 + 信封 JSON
python3 tools/gen_tools_header.py --check
python3 tools/gen_ui_tokens.py --check
python3 scripts/check_partitions.py
python3 scripts/check_size.py
```

### 5.1 已知边界(不是回归)

- 码库 `profiles` 在 BLE 契约里没有实现;`ref` 参数回落自由输入。
- 14 个 LEGACY 工具没有命令桥(范围外:`ble.ducky`、`rfid.*`、`gps.*`、本地 `tools.*`;
  见 `docs/02-plan.md` §5.9.6)。`ble.ducky` 因 BLE-only 控制通道与 HID 配对/GAP 冲突保留
  LEGACY;TFT 提供 `OPEN LEGACY`(单向交还旧菜单,重启回控制台)。
- `subghz.replay` 捕获在无外部信号时也会被噪声填满 4096 边(CC1101 OOK 灵敏度高);
  "捕获到的是信号还是噪声"由 UI 的 pulses/RSSI 呈现,不自动判定。
- 空口闭环(24 bit EV1527)已通过:C3 `SEND` → DIV 解码/存码 → 再生回放 → C3 `RX`;
  但 C3 的 YS-RF34DL 模块一次解码后失聪,连续批量测试需反复断电;C3 侧第 4 字节
  (元数据/振荡器)未完全解释。IR 发射未接真实家电验证。
- 浏览器验收(串口隧道/AP 直连)与 SSE 全是 **div.13 历史**;div.14 起没有 HTTP。
  **手机 BLE 已上机**(div.15,14/14 + 120 s);**Watch 仍未上机**,手机低 MTU(23)未复测。
- BLE 通道用 C3 central 验过 hello/auth/tools/cmd/event/state/5 次错 PIN,以及 **MTU 23 与 247**
  的分片;**手机/nRF Connect 与中间 MTU(64/128/185)未验**,与 legacy BLE spam/sniffer
  同时运行未验。
- 捕获自动存盘在**保留 SD 挂载**后连续两次成功;若卡在运行中被拔,仍会 `saved:0`(诚实报告)。
- 许可冲突(RF24 GPL-2.0-only × arduinoFFT GPL-3.0)仍在,公开 Release 前处理。
