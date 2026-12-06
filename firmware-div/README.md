# firmware-div — ESP32-DIV V2.0 固件分支

状态:**MVP-1 + BLE R6(含低 MTU)+ Sub-GHz 捕获加固(0.8.0-div.7,2026-12-06)** · 上游源码 vendored ·
HTTP/SSE 控制台 + 12 个服务工具 + TFT 通用/6 个专用面板 + 49 条描述符;
R1 已 GO(无电芯、NRF 三路在位,`battery=unsupported`)、SD 1 MHz 挂载;
**设备验收 0 failures(13 张快照)**;主机浏览器(串口隧道)验了桌面/移动布局与
wifi.scan 真数据。空口回放/IR 发射仍未闭环,见
[`../docs/evidence/2026-12-06-div-mvp1.md`](../docs/evidence/2026-12-06-div-mvp1.md)、
[`../docs/evidence/2026-12-06-div-mvp1-b.md`](../docs/evidence/2026-12-06-div-mvp1-b.md)、
[`../docs/evidence/2026-12-06-div-browser.md`](../docs/evidence/2026-12-06-div-browser.md)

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
| `src/` | 上游 v1.7.2 源码 + V2 适配补丁 + DIV 增量(下列) |
| `src/div_core.*` | 49 描述符注册表、JSON 信封、cmd 校验、LED/事件(纯 C++,可主机测试) |
| `src/div_rt.*` | caps/state/事件环、资源组(radio/spi/ir)、SD 在线状态、控制台 tick |
| `src/div_services.*` + `div_svc_*.cpp` | 服务派发与 12 个工具实现(wifi/ble/nrf/subghz/ir/sys) |
| `src/div_http.*` | `WiFiServer` 上的最小 HTTP/1.1 + SSE(`/api/hello|state|tools|events|sse|cmd`) |
| `src/ui_shell.*` + `ui_tool.*` | TFT 外壳与通用/专用面板(ARM/confirm、STOP、LEGACY 交接) |
| `src/div_debug.*` | 串口测试钩子:`UI …` / `HTTP …` / `NET …` |
| `tools/` | `tools.json`(注册表源)、`gen_tools_header.py`、契约测试、`div_host_test.sh`、`div_ui.py`、`div_device_check.py` |
| `scripts/embed_web.py` | 构建前由 `web/` 生成 `src/web/index.html.gz` + `div_web_asset.h` |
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
| RAM | 187,568 / 327,680 B = **57.2%** |
| Flash | 1,958,789 / **3,342,336 B** = **58.6%** |
| firmware.bin | 1,959,152 B |
| sha256 | `957d03606ed6e112e4814d75007fb08b886aefa80a8d77096267054439c91300` |
| 体积门 | `scripts/check_size.py` 1,959,152 / 3,342,336 = **58.6%**,上限 70% |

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

## 5. MVP-1 控制台(2026-12-06)

设备启动后 AP `DIV-R1`(`192.168.4.1`),同一页面按 `/api/hello` 的 `target` 自动切到 DIV
控制台;C3 路径不变。C3/DIV 共用 `web/` 单一源,`tools/build_web.py --target div` 生成 gzip
页面并由 `scripts/embed_web.py` 注入 `-DDIV_BUILD/-DDIV_UI`。

| 入口 | 说明 |
|---|---|
| `GET /` | 内嵌 gzip 页面(49,482 B,gz) |
| `GET /api/hello` | chunked 流式(49 条摘要 + caps/limits;不占 16 KB 堆);`?lite=1` 只回 caps/limits |
| `GET /api/state` / `/api/events?since=` | 状态与事件环回放(支持 `Last-Event-ID`) |
| `GET /api/tools` | chunked 49 条完整描述符;附加 `?page=&n=` 供小堆客户端 |
| `GET /api/rows?tool=` | AP/BLE/SD 表格行快照(事件 data 仅 192 B,放不下 32 行) |
| `GET /api/events` | 事件环逐条 chunked 流式(满环 ~16 KB,不再 malloc 大块) |
| `GET /api/sse` | 未命名 `data:` 帧:hello → state(≤5 Hz 唤醒/1 Hz 空闲)→ event → ping |
| `POST /api/cmd` | 校验 → 资源组/ARM/confirm → 派发;`ack.accepted` 只表示受理 |

串口测试钩子(115200):`UI INFO|PING|HOME|TOOL <id>|KEY UP|DOWN|LEFT|RIGHT|SELECT|TAP x y|SNAP`、
`HTTP GET|POST|SSE`、`SSE HEX <secs> [since]`、`SUBGHZ EDGES|TXTEST`、`NET INFO|JOIN`;客户端
`tools/div_ui.py`、`tools/div_device_check.py`。

主机浏览器验收(主机无 Wi-Fi 网卡,不走 AP):`tools/div_serial_http_proxy.py` 把
`http://127.0.0.1:8099/` 的页面与 `/api/*` 经串口隧道转给固件回环 HTTP 服务,页面用固件内嵌
同一份 gzip;真机结果见 [`../docs/evidence/2026-12-06-div-browser.md`](../docs/evidence/2026-12-06-div-browser.md)。

主机守门:

```bash
./tools/div_host_test.sh                # 契约 + ASan div_core 表遍历 + 信封 JSON
python3 tools/gen_tools_header.py --check
python3 tools/gen_ui_tokens.py --check
python3 scripts/check_partitions.py
python3 scripts/check_size.py
```

### 5.1 已知边界(不是回归)

- `/api/profiles` 未实现(404);Web 对 `ref` 参数回落自由输入。
- 37 个 LEGACY 工具没有命令桥:`/api/cmd` 返回 `UNSUPPORTED`;TFT 提供 `OPEN LEGACY`(端口 80
  交还旧菜单,单向,重启回控制台)。
- `subghz.replay` 捕获在无外部信号时也会被噪声填满 4096 边(CC1101 OOK 灵敏度高);
  "捕获到的是信号还是噪声"由 UI 的 pulses/RSSI 呈现,不自动判定。
- 空口闭环未完成:C3 `SEND` 可发,DIV 捕获已从“4096 边/27 假帧”改善到干净时
  “51 边/1 帧”,replay 任务不再卡死且一帧连续发完(`0.8.0-div.6`),但 C3 仍未解码;
  见 [`../docs/evidence/2026-12-06-div-replay.md`](../docs/evidence/2026-12-06-div-replay.md)。
  IR 发射未接真实家电验证。
- 浏览器验收走串口隧道,**手机在 `DIV-R1` AP 下直连仍未验**;SSE 事件修复(8 KB 缓冲)后
  done/err 可达,但真实 Wi-Fi 下的时延未测。
- BLE 通道用 C3 central 验过 hello/auth/tools/cmd/event/state/5 次错 PIN,以及 **MTU 23 与 247**
  的分片;**手机/nRF Connect 与中间 MTU(64/128/185)未验**,与 legacy BLE spam/sniffer
  同时运行未验。
- 捕获自动存盘在**保留 SD 挂载**后连续两次成功;若卡在运行中被拔,仍会 `saved:0`(诚实报告)。
- 许可冲突(RF24 GPL-2.0-only × arduinoFFT GPL-3.0)仍在,公开 Release 前处理。
