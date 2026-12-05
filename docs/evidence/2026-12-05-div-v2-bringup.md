# 2026-12-05 · ESP32-DIV V2.0 bring-up(R1 前置 + R2 构建基线)

状态:**Build 基线通过(非上机验证)· Device 体检完成 · R1 gate GO(有条件,2026-12-05 21:30,见 §1.12–§1.14 与 §6;§3 的 BLOCKED 记录保留为历史)**
基线:`hw/esp32div @ 68b2bf5` + `firmware-div/`(已提交 `13d2b6b`);上游 `cifertech/ESP32-DIV v1.7.2`
关联:[`05-ref-esp32div.md`](../05-ref-esp32div.md) §1.4/§1.5/§13、[`02-plan.md`](../02-plan.md) §5.7

> **2026-12-05 13:45 更新(硬件已接):** R1 非交互项已完成并落数;交互项(PCF 按键、触摸、IR、
> WS2812、SD 插卡、BLE 手机连接、电池万用表)因用户暂不在设备旁**待补**。旧的 Device BLOCKED
> 记录保留在 §3 作为历史,实测见 **§3.1**。原固件已整片备份并恢复,回滚验证通过。

> **以下 Build 段写于无硬件时。** 当时本机没有 `/dev/ttyACM*` / `/dev/ttyUSB*`,R1-1…R1-13
> 一项都没做;那段只证明「上游基线能在本机复现编译」,**不代表板子能启动、外设能用**。
> 实际 R1 上机结果见 **§3.1**。

## 1. Build(R2 基线)

### 1.1 工具链(与上游对齐)

| 项 | 值 |
|---|---|
| PlatformIO | 6.2.0(`~/.platformio/penv/bin/pio`) |
| platform | `espressif32@7.1.3` |
| Arduino core | **2.0.17**(`framework-arduinoespressif32@4.20017.260907+sha.dcc1105b`) |
| ESP-IDF | 4.4.x(core 2.0.17 自带 SDK) |
| 编译器 | `toolchain-xtensa-esp32s3@8.4.0+2021r2-patch5` |
| 板级定义 | `esp32-s3-devkitc-1`(8 MB 定义,`board_upload.flash_size=16MB` 覆盖;无 PSRAM) |
| 分区 | `firmware-div/partitions-div.csv`,设备实测 8 MB 表(见 §1.6) |

**为什么不是本机已装的 core 3.3.12:** 上游 v1.7.2 用 core 2.0.17(IDF 4.4.5)编译,
源码依赖 `ledcSetup`/`ledcAttachPin`、`esp_event_loop.h`、`NimBLE-Arduino 1.4.2`;
core 3.x 已删除/不兼容。R2 基线必须锁 2.0.17;升级 3.x 是单独移植,不是 R2。

### 1.2 命令与结果

```bash
export PATH="$HOME/.platformio/penv/bin:$PATH"
cd firmware-div
pio run -t clean -e div
pio run -e div
```

| 项 | 实测 |
|---|---|
| 结果 | **SUCCESS**(clean build 113.43 s;增量 113.03 s) |
| RAM | **135,680 B / 327,680 B = 41.4%** |
| Flash(app) | **1,802,961 B / 1,966,080 B = 91.7%** |
| firmware.bin | **1,803,328 B** |
| sha256(firmware.bin) | `c7f76322becf49b8a6774e98e35ceead4306a30ff898262fd850f978f13e4744` |
| sha256(partitions.bin) | `0a8b5720e7b77ff11f1462458c3a509dee79224e5279898f26d6a2e3ae0517b7` |
| image_info | ESP32-S3,5 segments,Checksum/Validation Hash 均 valid |
| 可复现 | 增量与 clean 构建 **sha256 相同**(`c7f76322…4744`) |

分区解析(`.pio/build/div/partitions.bin`):nvs `0x9000/0x5000`、otadata `0xe000/0x2000`、
app0 `0x10000/0x1E0000`、app1 `0x1F0000/0x1E0000`、spiffs `0x3D0000/0x20000`、
coredump `0x3F0000/0x10000` — 与上游表一致。

### 1.3 与上游发布物 / 文档的差异

| 项 | 上游 v1.7.2 发布物 | 本次构建 | 差异 |
|---|---:|---:|---|
| app 镜像 | 1,743,424 B | 1,803,328 B | **+59,904 B(+3.4%)** |
| 槽占用 | 88.7% | **91.7%** | +3.0 个百分点 |
| 槽余量 | ~217 KiB | **~158.9 KiB(162,752 B)** | 少约 58 KiB |

差异来自依赖 pin(TFT_eSPI 2.5.43、IRremoteESP8266 2.8.6、NimBLE 1.4.2、RF24 1.4.11 等)
与上游「master 手装库」不完全一致;`ESP32DIV_VERSION` 仍为 `v1.7.2`。
**含义:全量 + 三端再加 +110–180 KB 会贴槽顶甚至超出 1,966,080 B;R2 的重分区建议从
「可选」升为「R5 前必须」。**

### 1.4 为编译通过做的两处改动(不改业务逻辑)

1. **链接允许重复定义**:上游 `wifi.cpp` 覆盖 IDF 的 `ieee80211_raw_frame_sanity_check()`;
   Arduino core 2.0.17 的 esp32s3 链接行带 `-zmuldefs`(上游 `Libraries/platform.txt`),
   PlatformIO 不传。`platformio.ini` 显式加 `-Wl,--allow-multiple-definition`。
2. **SmartRC 全局变量改名**:SmartRC 2.5.7 的 `bool spi` 与 TFT_eSPI 的 `SPIClass spi`
   全局重名(上游靠 `-zmuldefs` 掩盖,存在写坏 SPI 对象的隐患)。vendored 驱动里把
   `bool spi` → `bool smartrc_spi_mode`(4 处,纯改名),见
   [`patches/0001-smartrc-rename-spi.patch`](../../firmware-div/patches/0001-smartrc-rename-spi.patch)。

### 1.5 依赖 pin

| 依赖 | 版本 |
|---|---|
| TFT_eSPI | 2.5.43 |
| NimBLE-Arduino | 1.4.2 |
| IRremoteESP8266 | 2.8.6 |
| PCF8574 library | 2.4.0 |
| XPT2046_Touchscreen | `1.4.0+sha.f956c5d`(GitHub commit `f956c5d8…`) |
| RF24 | 1.4.11 |
| rc-switch | 2.6.4 |
| arduinoFFT | 1.6.2 |
| ArduinoJson | 6.18.0 |
| Adafruit PN532 | 1.3.4 |
| SmartRC-CC1101 | 2.5.7(vendored + 改名补丁) |

### 1.6 R2 8 MB 分区对齐(2026-12-05 17:15,当前)

设备实测是 **8 MB 标准表**,原 §1.2 的 4 MB 表是上游假设,已不再用于构建。
`firmware-div/partitions-div.csv` 改为设备实测表:

| 分区 | 偏移/大小 |
|---|---|
| nvs | 0x9000/0x5000 |
| otadata | 0xE000/0x2000 |
| app0 | 0x10000/0x330000(3264 KB) |
| app1 | 0x340000/0x330000 |
| spiffs | 0x670000/0x180000(1536 KB) |
| coredump | 0x7F0000/0x10000 |

- `firmware-div/scripts/check_partitions.py` 逐项校验,并作为 `buildprog` 前置动作
  (`extra_scripts = pre:scripts/pio_check_partitions.py`);
- clean build:**RAM 135,680/327,680(41.4%)、Flash 1,802,961/3,342,336(53.9%)**,
  `firmware.bin` 1,803,328 B、sha256 `c7f76322…e4744`(app 镜像未变);
- 体积门 `scripts/check_size.py`:1,803,328 / 3,342,336 = **54.0%**,上限 70%;
- 0x800000 之后 8 MB 仍未分配;未做 2×4 MB app 重分区;
- 旧 §1.2/§1.3 的 4 MB 数字**保留为历史**,以本节为当前构建基线。

### 1.7 R2 备份/恢复工具(2026-12-05 17:40)

`firmware-div/scripts/div_backup.py` 把 R1 手工流程固化成四条命令:

| 命令 | 作用 |
|---|---|
| `preflight` | `flash_id` 必须是 ESP32-S3 + 16 MB;读 0x8000 表并逐项比对 8 MB 实测表 |
| `backup` | 读整片 16 MB、写 `.sha256`、`verify_flash`;拒绝覆盖已有文件 |
| `verify` | 16 MiB + `verify_flash` |
| `restore` | 16 MiB + sha 匹配后才 `write_flash` + `verify_flash` |

- 实机只读预检通过(`/dev/ttyUSB0`,ESP32-S3,16 MB,表为 nvs/otadata/app0/app1/spiffs/coredump,
  与实测一致);**没有重跑 restore**(避免无必要写片,已有手工恢复验证)。
- 主机解析测试:`python3 -m unittest firmware-div/scripts/test_div_backup.py -v` → **2 tests OK**。

### 1.8 R2 备份/烧写闸实测(2026-12-05 17:50)

| 项 | 结果 |
|---|---|
| 新 16 MB 只读备份 | `div-v2-pre-r2-2026-12-05.bin`,sha256 `224577fa…7098`,与 2026-12-05 原片**逐字节相同**;`verify_flash OK` |
| `div_flash.py --dry-run` | preflight(S3/16 MB/8 MB 表)、app 1,803,328 B ≤ 0x330000、备份 sha 匹配、命令打印;**未写片** |
| `div_backup.py restore --dry-run` | 16 MiB + sha 匹配 + preflight 后只打印写回/校验命令;**未写片** |
| app 镜像 | `esptool image_info`:checksum 54 valid、validation hash valid、entry 0x40377a54 |
| Host tests | `unittest discover -s firmware-div/scripts -p 'test_*.py'` → **5 tests OK** |
| env:div 上机 | **未写**;等待设备写入授权(已有原片 + 恢复脚本) |

> **2026-12-05 17:50 已更新:** 授权后已实际烧写并启动,见 §1.9;本表“未写片/未烧录”只代表
> 17:50 做 dry-run 那一刻的闸状态。

### 1.9 R2 env:div 上机启动(2026-12-05 17:50)

| 项 | 结果 |
|---|---|
| 首次烧 `env:div` | 能到 `[boot] ready`,但随后 `statusBar` **stack canary panic**;同时持续 `Pin 255 is not ADC pin!` |
| 根因 | V2 `BATTERY_ADC_PIN=-1` 仍被 `readBatteryVoltage()` 当 ADC 读;`statusBar` 任务栈只有 2048 B |
| 修复 | 无 ADC 时返回 0;`statusBar` 栈 2048→4096;见 `patches/0002-v2-battery-statusbar.patch` |
| 修复后 build | clean **122.58 s**,`firmware.bin` **1,800,672 B**,sha256 `b109275f…4581`,53.9%;`image_info` checksum 55 / validation hash 均 valid |
| 修复后启动 | 12 s 捕获:`[boot] ready`,无 panic、无 ADC 报错(`boot-env-div-fixed.txt`);**60 s 稳定性捕获同样无 panic/ADC 错误**(`boot-env-div-60s.txt`) |
| 回滚 | 16 MB 原片恢复 + `verify_flash OK`;`v1.9.1` 正常启动(`boot-restored-after-fix.txt`) |
| R2 gate | **串口启动 PASS**;TFT/触摸/射频的视觉/行为未验,仍属 R1/R4 范围 |
| 最终状态 | 原片恢复后 `v1.9.1` 再次启动确认(`boot-stock-final.txt`) |
| 备注 | 测试后 stock 电量读数变为 3.00 V / `IP5306 0xF2`,与上午 4.20 V 不同;R1-9 万用表项待复核 |

> **2026-12-05 21:15 补记:** 收尾时 stock 又读回 **4.20 V / Charging YES**
> (`boot-stock-final-r1.txt:43`),与本节 17:50 的 3.00 V(`boot-restored-after-fix.txt:44`)
> 不一致;两次读数都保留,跳变原因未定——这正是 R1-9 要用万用表直接测电芯的原因。
>
> **2026-12-05 21:30 更新:** 用户确认**拔 USB 立即断电 → 本机未装电芯**;3.00 V 与 4.20 V 都是
> 无电池时的 USB/充电读数,不是电芯电压;R1-9 改 **N/A**,见 §1.14。

### 1.10 R1 交互补测(2026-12-05 20:40–21:10)

探针 `probe`(sha256 `1756e498…` 之前版本 + 后续 SD 速度/CS 补丁)烧 app0,原片已恢复
(`verify_flash OK`)。用户在场逐项操作。

| 项 | 实测 | 判定 |
|---|---|---|
| PCF 五键 | 35 s,`0xFF→0xF7/0xEF/0xDF/0xBF/0x7F→0xFF`;LEFT/RIGHT/DOWN/SELECT/UP 各 1 次 | **PASS** |
| 触摸原始 | 首轮前两点超时,后三点有样本;重跑五点全有样本,原始 x 150..3839 / y 248..3629 | 有触摸 |
| 触摸校准 | TFT_eSPI 四点: **`276,3523,217,3467,6`** | **PASS** |
| 触摸映射 | 240×320 竖屏:TL(7,7)、TR(236,9)、BR(229,319)、BL(7,319)、中心(124,154) | **PASS**,约 ±4 px |
| SD 卡 | `CD38` 插卡 0 / 拔卡 1;热插拔 `0→1→0`;卡 `cardType=3`,`15,931,539,456 B`,31,116,288 扇区 | **PASS** |
| SD 挂载/读写 | 探针在 **1 MHz** 挂载成功,列 `System Volume Information`/`TFR_CODE`/`ducky`,写读 `r1 180357` | **PASS** |
| SD 与 stock | stock `v1.9.1` 检测到卡但 `SD.begin` 失败(`r1=0x01`);探针 4 MHz 也失败、1 MHz 成功 | **stock 4 MHz 初始化问题,不是卡坏** |
| IR RX | GPIO21:NEC `0xFD00FF`、`0xFD08F7` + repeat,另有 UNKNOWN 帧 | **PASS** |
| IR TX | GPIO14:NEC `0x20DF10EF` 连发 5 次,手机相机可见闪烁 | **PASS** |
| WS2812 | GPIO1:红/绿/蓝/灭,目视正常 | **PASS** |
| 电池 | IP5306 0x75 全寄存器已读;stock 本次报 **4.20 V / Charging YES**;万用表未测 | **部分**(当时);**21:30:** R1-9=N/A(无电芯,§1.14) |
| 最终状态 | 原片恢复+校验,stock `v1.9.1` 启动;卡仍在槽内 | PASS |

日志:`pcf-interactive.txt`、`touch-interactive-2.txt`、`touchcal.txt`、`touchmap.txt`、
`sdhot-interactive.txt`、`sd-interactive-5.txt`、`ir-interactive.txt`、`ir-tx.txt`、
`led-interactive.txt`、`battery-interactive.txt`、`boot-stock-with-sd.txt`。

**结论**:R1-4/5/6/10/11 由「待补」转为 **PASS**;R1-9 只差万用表;R1-8 的 NRF #1 仍是硬件问题;
stock 4 MHz SD 初始化失败是 R2/R3 要修的产品问题(探针 1 MHz 证明硬件可用)。
**21:30 更新:** R1-9 改 **N/A**(无电芯)、NRF #1 已由 §1.13 定性为 CS 争用——见 §1.14/§6。

### 1.11 R1 收尾(2026-12-05 21:15)

| 项 | 结果 |
|---|---|
| PCF 20 次/键 | LEFT/RIGHT/DOWN/SELECT/UP 各 **20/20**,120 s 无丢键(`pcf-20each-valid.txt`) |
| 触摸中心漂移 | 10 次:x **121–127**、y **155–159**(标称中心 120,160,±3 px) |
| Heap | 探针空闲 `free=290,144` / `min=284,264` / maxblock `253,940`;PSRAM 0(`heap-id.txt`) |
| 最终状态 | 原片恢复+`verify_flash OK`;stock `v1.9.1` 启动;SD 卡仍在槽内,stock 4 MHz 仍挂载失败 |
| R1 剩余 | R1-9 万用表电压(当时);**21:25 更新:NRF #1 已由 §1.13 证实正常**;**21:30 更新:R1-9 改 N/A(无电芯,§1.14),R1 无剩余设备项** |

### 1.12 R2 SD 降速修复上机(2026-12-05 21:20)

`firmware-div/src/utils.cpp`/`bluetooth.cpp` 的 SD 挂载改为先拉高 CC1101(CS5)/触摸(CS18)/nRF CS,
再 **1 MHz 首挂、失败回退 4 MHz**;所有入口(含 ESB)走 `sdMountChipSelect()`。

| 项 | 结果 |
|---|---|
| build | clean **142.71 s**,`firmware.bin` **1,800,912 B**,sha256 `7d1deea5…1687`,53.9% |
| env:div 启动 | `[SD] mounted cs=10 @1000000Hz` → `SD Card detected` → `[boot] ready`;无 panic |
| 证据 | `env-div-sd-fix-boot.txt` |
| 代价 | 挂载后 SD I/O 为 1 MHz(约 4× 慢);4 MHz 回退分支本机未触发 |

### 1.13 NRF #1 重新定性(2026-12-05 21:25)

| 项 | 结果 |
|---|---|
| `nrfdiag` | #1/#2/#3 在 **1/4/8 MHz** 都读到 `st=0E cfg=08 aw=03 ch=02 set=0F`,RF_CH 写 0x2A 回读 OK |
| MISO | 三路 idle 高、CSN 拉低后驱动;无 all-FF/短路 |
| `nrf 1`(冷启动) | **begin=1 connected=1**,Model nRF24L01+,channel 76 |
| #1→#2 | `sent=65 recv=100/100`(数据全到,ACK 65%) |
| #2→#1 | `sent=4 recv=4/100`(#2 发射弱) |
| #3→#1 | `sent=100 recv=100/100` |
| #2↔#3 基线 | #2→#3 `sent=40 recv=45`;#3→#2 `50/50`(recv>sent 是旧 FIFO 计数口径) |
| 结论 | #1 **硬件/链路正常**;早先 FAIL 是其他 CSN 未拉高;#2 发射仍弱,#1 无问题 |

日志:`nrfdiag.txt`、`nrf1-after-diag.txt`。设备当前跑探针,测完链路后恢复原片。

### 1.14 电池定性(N/A)与 R1 gate 判定(2026-12-05 21:30)

用户当场确认:**拔掉 USB 后设备立即断电 → 本机没有装电芯**。

| 项 | 结果 |
|---|---|
| 电池 | **无电芯**;IP5306 0x75 只反映 USB 输入/充电状态 |
| 3.00 V / 4.20 V | 均为**无电池时的 USB/充电读数**(§1.9),不是电芯电压;两者差异不再追 |
| R1-9 | **N/A**(无电芯,不作为 gate 条件) |
| 能力 | `caps.battery=unsupported`;电池图标/电量面板不得点亮 |

**R1 gate:GO(有条件,2026-12-05 21:30)。** R1-1…R1-13 全部 PASS 或 N/A,能力矩阵按实测写死:

| cap | 值 |
|---|---|
| `nrf24` | `present`;**#2 tx weak**(#2→#1 `sent=4 recv=4/100`,其余链路 100/100) |
| `battery` | `unsupported`(无电芯) |
| `sd` | `1mhz-mount`(补丁 0003;stock 4 MHz 仍失败) |

边界:**R3 可开工**;但**桥接/TFT 外壳代码在 R3 规格评审通过前不写**(这是下一步边界,不是本次动作)。

### 1.15 R1 gate GO + CI 首跑(2026-12-05 21:35)

| 项 | 结果 |
|---|---|
| 电池存在性 | 用户拔 USB 后设备**立即断电** → 本机**无电芯**;R1-9 记 **N/A**,`caps.battery=unsupported` |
| R1 gate | **GO(有条件)**:R1 全部 PASS 或 N/A;caps = `nrf24=present(#2 tx weak)`、`battery=unsupported`、`sd=1mhz-mount` |
| 推送 | `ba492de` → `origin/hw/esp32div`(远端分支已建) |
| CI | **DIV build run 47525438290 PASS**,2m22s;Host tests / 8MB 表 / build / size 全绿 |
| 设备 | 原片 `v1.9.1` 已恢复并 verify;SD 卡仍在槽内(stock 4 MHz 仍挂载失败,`env:div` 已由 0003 修复) |

### 1.16 首个 TFT shell preview(2026-12-05 22:20)

| 项 | 结果 |
|---|---|
| 版本 | `[div] version=0.8.0-div.1`;上游 banner 仍 v1.7.2(基线) |
| 构建 | clean **113.77 s**,`firmware.bin` **1,809,792 B / 3,342,336 = 54.1%**,sha256 `7c3668af…3a6d` |
| 首页 | 3×3:WiFi/2.4G/BLE/SubGHz/IR/RFID/GPS/SYS/LEGACY;显示 `DIV // SHELL`、SD、HEAP;用户确认正常 |
| 分类/详情 | 49 工具按 cat 分页;详情显示 id/cat/caps/danger;`CAP MISSING` / `AUTHORIZED DEVICES ONLY`;用户确认可达 |
| LEGACY | `OPEN LEGACY` 回旧菜单;用户确认正常;PCF 方向/确认可用 |
| 触摸校准 | 旧 4 点校准把 raw Y 方向存反(顶 3386/底 545);shell 新增 **9 点校准**、均值+中值、按压/释放去抖;用户确认 **SAVED 且位置对准** |
| 单击防抖 | 单击曾频繁变双击;改为一次按压只触发一次 + 释放稳定 **350 ms** + 动作后 **700 ms** 锁定;用户确认 **3/3 只触发一次** |
| 旧校准页 | 同一 Y 反转 + 无释放锁已修(`utils.cpp TouchCalib`) |
| 范围 | 首个可运行 preview:shell + 49 列表 + LEGACY;还没有 12 个专用面板/6 类服务/Web 通用面板 |

日志:`shell-boot.txt`、`shell-touchfix-boot.txt`、`shell-final-boot.txt`;校准 raw 值来自 `/tmp/div-cal-serial.log`
(x 637..3565,y top 3386 / bottom 545)。

### 1.17 Shell 局部刷新(2026-12-05 22:30)

焦点移动不再整屏 `fillScreen`:

| 场景 | 重绘范围 |
|---|---|
| 首页方向键移动 | 只重绘旧格 + 新格两格 |
| 分类页方向键移动 | 只重绘旧行 + 新行;进出 `BACK` 时再重绘页脚 |
| 翻页 / 进分类 / 进详情 / 回退 | 仍整屏重绘(布局变化) |

- 用户实测:**明显变快,无整屏闪,无残影**。
- 构建:1,809,952 B / 3,342,336 = 54.2%,sha256 `f595554a…10c3`。
- 触摸/防抖逻辑未改。

### 1.18 Shell 直启 3 个高频工具(2026-12-05 22:38)

不再所有详情都下交旧菜单;以下三个只读工具从 shell 直接调用旧 feature body,退出后回 shell:

| 工具 | 入口 | 结果 |
|---|---|---|
| `wifi.scan` | `WifiScan::wifiscanSetup/Loop`,submenu=5 | 用户确认:进入扫描器,退出回 shell |
| `nrf.scanner` | `Scanner::scannerSetup/Loop`,submenu=0 | 用户确认:正常进/回 |
| `ble.scan` | `BleScan::bleScanSetup/Loop`,submenu=7 | 用户确认:正常进/回 |

- 退出路径:feature 置 `feature_exit_requested` → shell 复位 `feature_active/in_sub_menu/current_submenu_index` → `drawHome()`。
- 其余 46 个工具仍走 `OPEN LEGACY`(旧菜单),后续按 12 个高频工具继续接入。
- 构建:**1,810,368 B / 3,342,336 = 54.2%**,sha256 `8ad5090a…a5e2`;用户实测通过。

## 2. Host

- 独立 worktree:`/home/myf/DSH/Dev/rf-lab-div`(`hw/esp32div @ 68b2bf5`);
  master 主工作区 `/home/myf/DSH/Dev/rf-lab` 的 CC1101 未提交改动**原样保留**,未 commit/stash/删除。
- 上游来源:`https://codeload.github.com/cifertech/ESP32-DIV/tar.gz/refs/tags/v1.7.2`,
  sha256 `42017528b6f501ff3fbc3675b31da8bf5d7522d36409c480c921c96814096bb8`。
- 本仓库主机测试(`tools/host_test.sh`)面向 C3,未用于 DIV;上游无主机测试/CI。
- 未做:分区分区门脚本、`div.yml` CI、体积门阈值。
  > **17:20 更新:** 三项已补(见 §1.6):`check_partitions.py`、`check_size.py`、
  > `.github/workflows/div.yml`;均未推送、未跑 CI(**21:35 更新:已推送 `ba492de`,CI PASS**)。

## 3. Device

**BLOCKED。** 2026-12-05 09:21 检查:

| 检查 | 结果 |
|---|---|
| `/dev/ttyACM*` | 不存在 |
| `/dev/ttyUSB*` | 不存在 |
| `/dev/serial/by-id` | 不存在 |
| `lsusb` | 仅两个 root hub,无 USB 设备 |
| `dmesg`(cp210x/ch341/ftdi) | 无记录 |

DIV V2.0 走 CP2102,正常应出现 `/dev/ttyUSB0`。因此:

- **R1-1 备份/回滚**、R1-2 Flash/PSRAM/MAC、R1-3 I²C、R1-4 PCF、R1-5 触摸、R1-6 SD、
  R1-7 CC1101、R1-8 NRF24、R1-9 电池、R1-10 IR、R1-11 灯/蜂鸣、R1-12 BLE、R1-13 基线:
  **全部未执行**,没有任何实测值。
- 未烧写、未读分区、未写 `0x8000`。
- `docs/05` §1.4/§1.5 **没有回写**:没有上机值,不能把「待确认」改成猜测值。

## 3.1 R1 上机实测(2026-12-05 12:58–13:50,CP2102 `/dev/ttyUSB0`)

设备:ESP32-S3 QFN56 rev0.2,MAC `80:45:6B:43:C1:E4`,**16 MB Flash,无 PSRAM**,
SDK `v4.4.7-dirty`(platform 7.1.3 / core 2.0.17)。

**原固件不是上游 v1.7.2。** boot log 明示 `Version: v1.9.1`、`Modified: SilentFOX`、
`github.com/silentfox2023`,并带 `boot mode=0 (DIV/DroneX)`、`rid-lock`、IP5306 电池监控。
因此 R1 的“原固件”按 **v1.9.1 SilentFOX 整片 16 MB** 处理,不再假设是 cifertech 原版。

### 3.1.1 备份 / 回滚(R1-1)

| 项 | 实测 |
|---|---|
| 备份文件 | `/home/myf/DSH/Dev/div-backups/div-v2-original-2026-12-05.bin` |
| 大小 | **16,777,216 B** |
| sha256 | `224577fac7a178fa284362dc18ff11e27999f601a450e12b107b63015fe17098` |
| 回读校验 | `verify_flash` **OK(digest matched)** |
| 恢复 | `write_flash 0x0` 16 MB,Hash verified,56.9 s |
| 回滚启动 | **v1.9.1** 正常启动;PCF 0x20、SD 无卡、电池 4.20V,与备份前 boot log 一致 |
| C3 备份 | `/home/myf/DSH/Dev/div-backups/c3-original-2026-12-05.bin`,**4,194,304 B**,sha256 `76dc167dc3df76a0788e4da1544ea82045597628cf7120546278c9c44dfcc331`;verify OK |
| C3 恢复启动 | RF-Lab `build=9f958f8+dirty`,OLED ok、20 个码库、`net LAN OK 192.168.5.139` |
| 恢复后回读 | DIV `verify_flash` **OK**;C3 `verify_flash` **OK**(`verify-restored.txt` / `c3-verify-restored.txt`) |

### 3.1.2 Flash / 分区 / PSRAM(R1-2)

| 项 | 实测 |
|---|---|
| Flash | 16 MB(esptool `Detected flash size: 16MB`;probe `flash=16777216`) |
| PSRAM | **无**(`psramFound=0`,`psram=0 B`) |
| MAC | `80:45:6B:43:C1:E4` |
| 芯片 | ESP32-S3(QFN56)rev0.2,2 核 |

设备实际分区(与 docs/05 §1.2 的 4 MB 表**不同**):

| 分区 | 偏移 | 大小 |
|---|---:|---:|
| nvs | 0x009000 | 20 KB |
| otadata | 0x00E000 | 8 KB |
| app0 | 0x010000 | **3264 KB(0x330000)** |
| app1 | 0x340000 | **3264 KB(0x330000)** |
| spiffs | 0x670000 | **1536 KB(0x180000)** |
| coredump | 0x7F0000 | 64 KB |

这是标准 8 MB Arduino 布局,16 MB 只用了前 8 MB。R2 的 `partitions-div.csv`(4 MB 表)
与此不同,**重分区/R2 烧写前必须先定表**。

> **2026-12-05 17:15 已更新:** 表已定——`partitions-div.csv` 改为本节的 8 MB 实测表,见 §1.6;
> 上面两句保留为 13:50 当时记录。

### 3.1.3 I²C / PCF(R1-3、R1-4 部分)

- `SDA=8 / SCL=9`:发现 **0x20(PCF8574)** 与 **0x75(IP5306)**;
- 0/1、5/6、4/5、1/2、2/3、15/16、47/48:无其他设备;
- **没有 0x55**;文档里的“0x55 疑似 EEPROM”在本机不成立,实际是 **0x75 电源管理**;
- PCF 自检:写 `0x00` 读 `0x00`、写 `0xFF` 读 `0xFF` → 总线/芯片正常;
- 两轮按键监视(300 s + 120 s)原始值恒 `0xFF`,**无任何位变化**(300 s 轮次日志被后续 120 s 轮次覆盖,结论相同;`pcf.txt` 保留 120 s + `pcftest`);用户暂不在设备旁,
  尚不能区分“没有物理键/touch-only”与“按键未接/坏”。**待补**:用户确认按键存在后复测。

> **2026-12-05 20:40 已更新:** 用户在场复测,五键 **20/20**(§1.10/§1.11);恒 `0xFF` 是当时
> 未按/时序问题,不是总线故障。上面 13:50 的“不能区分”保留为历史。

### 3.1.4 CC1101(R1-7)

- SRES 成功;PARTNUM `0x00`、**VERSION `0x14`**、MARC `0x01`;
- 写 433.92 MHz 后 FREQ 回读 `10 B0 71` → **433.920 MHz**;
- SRX 后 MARC `0x0D`、RSSI raw `-45` → **-96.5 dBm**;
- **风险记录**:上游 SmartRC 的 `SpiReadStatus/SpiWriteReg` 用 `while(digitalRead(MISO))`
  死等,首次探针在 CC1101 命令上直接挂死;R1 探针已改为带 20 ms 超时的裸 SPI。
  桥接/主固件不能直接沿用这个阻塞实现。

### 3.1.5 NRF24(R1-8)

| 路 | CE/CSN | 结果 |
|---|---|---|
| #1 | 15/4 | **FAIL**:16 MHz 与 4 MHz 均 `begin=0` / `isChipConnected=0`;疑似模块未插/坏 |
| #2 | 47/48 | PASS:`isChipConnected=1`,CONFIG/STATUS 可读,nRF24L01+ |
| #3 | 14/21 | PASS:同上;与 IR TX14 / RX21 互斥 |

**待补**:#1 实物是否在位;若在位再查焊接/CS。

> **2026-12-05 21:25 更新:** #1 冷启动 `nrf 1` → **begin=1**;三路在位,早期 FAIL 是其他 CSN
> 未拉高,见 §1.13。

### 3.1.6 电池(R1-9 部分)

- GPIO2:`raw=777, mv=674`;上游 V2 的 `BATTERY_ADC_PIN` 默认 **-1**(没有 ADC);
- 原固件通过 **IP5306 0x75** 报 4.20 V / Charging YES / 未充满;
- 探针读 IP5306 0x70..0x7F:`0x70=0x99,0x71=0x70,0x72=0x61,0x73=0xF6,0x78=0x00,
  0x79=0xC8,0x7A=0x00…`;具体电压换算待 datasheet/万用表对照;
- **结论:docs/05 的“电池 ADC 2 / 蜂鸣器共用 GPIO2”在本机不成立**,电池遥测走 IP5306。
- **待补**:万用表实测电芯电压;确认是否装电池(当前 USB 供电,Charging YES)。

> **2026-12-05 21:30 更新:** 已确认**未装电芯** → R1-9 记 **N/A**,`caps.battery=unsupported`;
> 上面的 4.20 V 是无电池 USB 读数(§1.14);标题里的“(部分)”保留为当时状态。

### 3.1.7 SD(R1-6)

- CD38=1、`SD.begin=0`,未挂载;用户尚未插卡。**待补**:插 FAT32 microSD 后重测挂载/读写/热插拔。

> **2026-12-05 20:40 已更新:** 插卡后探针在 **1 MHz** 挂载/写读/热插拔全部 PASS(§1.10);
> stock 4 MHz 仍失败。上面“待补”保留为 13:50 记录。

### 3.1.8 BLE / WiFi(R1-12)— C3 互测 **PASS**

用另一台 ESP32-C3(USB `/dev/ttyACM0`,4 MB,原 RF-Lab 固件)做 BLE central + WiFi STA,
DIV 烧探针并跑 `wifi` + `ble`;两台都先整片备份,测完各自恢复。

| 项 | 实测 |
|---|---|
| C3 识别 | ESP32-C3 QFN32 rev0.4,4 MB embedded,USB-Serial/JTAG,MAC `50:78:7d:62:1b:58` |
| C3 备份/恢复 | 4 MB sha256 `76dc167d…c331`;恢复后 `build=9f958f8+dirty`、OLED/20 码库/LAN 均正常 |
| BLE 发现 | C3 找到 `DIV-R1`(BLE MAC `80:45:6b:43:c1:e5`),RSSI **-58 / -60 dBm** |
| 连接 + MTU | 连接成功;client 侧 `getMTU()` = **247** |
| 服务器侧 MTU 打印 | DIV `onConnect` 里 `getPeerMTU()` 打印 **23** — 这是 MTU exchange 前的默认值,不是最终值;R6 的服务器代码要用 `onMTUChange`/交换后读取 |
| 正确 PIN | `write "1234"` → notify `OK`,连接保持 |
| 5 次错误 PIN | `wrong_pin=1..5`;第 5 次 C3 `write=0`,DIV `conn=0`,对端确认断开 → **策略可做(应用层)** |
| WiFi AP + BLE 共存 | C3 `coexist: wifi=3 ip=192.168.4.2 rssi=-50` 时 BLE 仍连接;DIV AP `192.168.4.1`、DIV BLE conn heap 203,296 |
| C3 heap | 连接期间 157,548;断开后 157,256 |

原始日志:`c3-ble-test2.txt`、`div-ble-test2.txt`;C3 备份/恢复见 `c3-*.txt`、`restore-both.txt`。

DIV 原固件对照:BLE init 176,184 → 127,968。

### 3.1.9 基线(R1-13 部分)

- 探针 `ready_ms=911`,空 heap ≈309,700;
- 原固件 banner 在 1 s 内出现,完整 boot log 见 `boot-original.txt`;
- 原固件启动时 PCF 打印 Button 0–2 Pressed、3–7 Released(读数不代表物理按键)。

### 3.1.10 探针与原始日志

- 独立工程 `firmware-div/probe/`(不并入 `env:div`,不碰 `src/`);
- `firmware.bin` **1,082,416 B**,sha256 `c8988d0dc099007c20f31b9684bd0f673fc5f94367bfa29aadbdbb3a85f3482c`;
- 烧写:app0 `0x10000` + 擦 otadata `0xE000`(不动 bootloader/分区表);已恢复原片;
- 日志目录:`docs/evidence/2026-12-05-div-v2/`(`flash_id.txt`、`boot-original.txt`、
  `read_flash_16mb.txt`、`verify_flash_16mb.txt`、`restore_16mb.txt`、`boot-restored.txt`、
  `probe-batch1/2.txt`、`pcf.txt`、`ble-wifi-partial.txt`、`boot-probe.txt`、`flash_probe.txt`)。

### 3.1.11 RF 收发互测(C3 YS-RF34DL ↔ DIV CC1101)— **PASS**

用 C3 的 RF-Lab 原固件(YS-RF34DL,433M 码库)与 DIV 探针的 CC1101 OOK 裸收/发做闭环。
C3 码库 `LIST` 显示 **20 条全是 433M**;取 `SEND 1`(`5555034B`)作测试码。
DIV 探针新增 `cc1101rx` / `cc1101replay` / `cc1101rxreplay`(GDO0=GPIO6,ASK/OOK 异步模式)。

| 方向 | 实测 |
|---|---|
| C3 TX | `SEND 1` → `ACK 0xF0`、`OK send id=1 band=433M code=5555034B (0xF0, 813/862ms)` |
| DIV RX | `cc1101rx 8` 抓到 **748 个边沿**;两种脉宽 **HIGH 380us / LOW 1013us**(另 HIGH 1014us / LOW 382us);初始空闲 LOW 2.5s |
| DIV TX | `cc1101rxreplay 8` 抓完立即回放 **748 edges** |
| C3 RX | 回放后 C3 打印 **`RX id=1 band=433M code=55550345`** |
| 结论 | **C3→DIV 接收、DIV→C3 接收都成立**;双向射频链路可用 |

**注意:** 回读码最后一字节 `0x4B → 0x45`,前 3 字节 `55 55 03` 一致。差异在 osc/帧尾字段,
说明“原始回放”在脉宽/帧尾上有轻微差别;R6 的控制面应按“收到有效帧”而不是“逐字节相等”断言,
或在重放后做标准码归一化。

原始日志:`c3-list.txt`、`c3-send1.txt`、`div-ook-rx.txt`、`div-ook-rxreplay2.txt`、
`c3-ook-rx2.txt`;DIV 测完已恢复 v1.9.1(`boot-div-after-rf.txt`),C3 未改动。

### 3.1.12 2.4GHz 能力(C3 WiFi/BLE 监听 + DIV NRF24 对测)

**边界先写清:** ESP32-C3 的 2.4GHz 是 WiFi/BLE 基带,**没有可导出 IQ 的宽带 SDR**;
它能做 WiFi promiscuous 计数/解析、BLE 扫描/连接,但**不能解 NRF24 的 GFSK 包**。
所以 NRF24 只用 DIV 自己的 #2/#3 做对测,C3 负责 DIV S3 的 WiFi/BLE 2.4GHz 监听。

#### C3 监听 DIV 的 ESP32-S3 2.4GHz

C3 独立工程 `firmware-div/probe-c3-24g/`(`env:c3sniff`):WiFi promiscuous(channel 1)
+ BLE 扫描。DIV 探针同时开 `wifi` AP 与 `ble` 广播。

| 项 | 实测 |
|---|---|
| C3 WiFi 监听 | 20s:total 636、mgmt 531、data 105、**beacon 506(~10/s)** |
| DIV AP | SSID **DIV-R1**,BSSID `82:45:6b:43:c1:e4`,RSSI **-50 dBm** |
| DIV BLE | `80:45:6b:43:c1:e5`,RSSI **-58 dBm** |
| C3 heap | 158,944 |
| 结论 | DIV 的 S3 WiFi/BLE **2.4GHz 发射成立**;C3 可做 WiFi/BLE 监听,但不是 NRF24 接收机 |

#### DIV NRF24 #2 ↔ #3 对测(#1 不参与)

同一块 shield 上 #2(CE47/CSN48)与 #3(CE14/CSN21),channel 76,1Mbps,自动 ACK,
`nrfpair` 双向各 50/100 包:

| 方向 | PA_MIN | PA_MAX |
|---|---|---|
| #2→#3 | **33/100**(两轮一致) | `sent=0, recv=5`(包被 #3 收到但 ACK 回不到 #2) |
| #3→#2 | **100/100** | **50/50** |

**判读:**

- #3 的 TX/RX 都正常(#3→#2 100/100);
- #2 的 RX 正常(#3→#2 100/100),但 **#2→#3 只有 ~33%**,PA_MAX 反而 ACK 失败;
- 两模块天线距离只有几厘米,PA_MAX 可能把 #3 前端/ACK 压饱和;但 PA_MIN 下 33% 仍偏低,
  更像 **#2 模块 TX/PA 或天线问题**,不是纯测试设置;
- **#1(15/4)仍完全失败**(16/4MHz `begin=0`),需要换模块/换位复测才能区分“模块坏”还是“座子坏”。

**结论:DIV 2.4GHz 能力“部分通过”** — S3 WiFi/BLE 发射已验证;NRF24 #3 链路可用,
#2 TX 边缘,#1 不可用。C3 不能替代 NRF24 接收机;要定位 #2 需物理换位或加衰减器。

原始日志:`c3-24g-monitor.txt`、`div-wifi-ble-for-c3.txt`、`div-nrf24-pair.txt`、
`div-nrf24-pair2.txt`、`div-nrf24-pair-pamax.txt`;两台设备测完均已恢复并 verify OK
(`restore-both-24g.txt`、`boot-both-after-24g.txt`)。

## 4. Unverified

> **2026-12-05 21:15 注:** 本节是 13:45 的旧状态;R1-4/5/6/10/11 已在 §1.10/§1.11
> 补测 **PASS**,以下“未做/待补”只代表当时。仍开放:R1-9 万用表;R1-8 已由 §1.13 推翻;stock 4 MHz SD 已由 §1.12 修复。
> **21:30 更新:** R1-9 已改 **N/A**(无电芯,§1.14);本节已无开放项。

1. 上游镜像在本板能否启动(`原功能启动`);boot log/分区/PSRAM 实值。
2. R1-1…R1-13 全部;尤其 PCF 地址/引脚、0x55 设备、触摸校准、三路 NRF、CC1101 VERSION。
3. 16 MB 重分区与从上游 4 MB 表迁移的可行性(未做)。
4. 双槽 OTA/回滚(DIV 自带 `Update.h` 的 SD 升级;RF-Lab 的 token/HTTP 方案未接)。
5. BLE 基线(NimBLE 广播/连接、MTU 247、WiFi AP 共存、5 次错误 PIN)。
6. 许可冲突未解决(见 §5),公开分发前必须处理。

## 5. GO / NO-GO

> **2026-12-05 21:15 注:本节是 13:45 的历史判定,已被 §5.1 与 §6 取代;保留原文不删。**

| 判定 | 结论 |
|---|---|
| **R1 体检** | **NO-GO / BLOCKED**:无硬件,矩阵空白,原固件未备份。**不能开始桥接/TFT 外壳。** |
| **R2 构建基线** | **GO(仅 Build)**:clean 可复现、sha 固定、镜像放得下 1,966,080 B 槽;但「原功能启动」未验,R2 gate 未闭合。 |
| **公开 Release** | **NO-GO**:RF24(GPL-2.0-only)与 arduinoFFT(GPL-3.0)许可不兼容,见 `firmware-div/THIRD_PARTY_NOTICES.md`。 |

**下一步(顺序):** 接上 DIV V2 的 CP2102 USB → `/dev/ttyUSB0` 出现 → R1-1 整片 16 MB 备份
+ sha256 → 回滚验证 → 再跑 §13 矩阵。备份前不烧写。

### 4.1 仍未验证(2026-12-05 13:50 更新)

> 13:50 的历史清单,保留不删;其中按键/触摸/SD/IR/WS2812/env:div 启动已在 §1.10/§1.11 完成,
> 当前开放项与 gate 判定见 **§6**。

1. **R1-4 按键**:PCF 总线自检通过,但两轮监视恒 `0xFF`;需用户确认是否有物理键,再决定 touch-only。
2. **R1-5 触摸**:四角+中心 raw 范围/死区/漂移、`settings.json` 原值 — 未做。
3. **R1-6 SD**:插卡后的挂载/读写/热插拔 — 未做(当前无卡)。
4. **R1-8 NRF #1**(旧):CE15/CSN4 曾未响应;§1.13 已证实正常,是 CS 争用。
5. **R1-9 电池**:IP5306 原始寄存器已读,电压换算与万用表对照、充/拔电行为 — 未做。
6. **R1-10 IR**:已知遥控器接收 + 手机摄像头看 TX — 未做。
7. **R1-11 WS2812**:三色目视 — 未做。
8. **R1-12 BLE**:已用 C3 互测 **PASS**(MTU 247 / 5 次错 PIN 断开 / AP 共存);手机侧未测,但协议侧已覆盖。
9. 16 MB 重分区、从实际 8 MB 表迁移、R2 `env:div` 在本机启动 — 未做。
10. 双槽 OTA/回滚(DIV 自带 SD 升级;RF-Lab token/HTTP 方案)— 未接。
11. 许可冲突(RF24 GPL-2.0-only × arduinoFFT GPL-3.0)— 未解决。

### 5.1 更新后的判定(2026-12-05 13:50)

> 13:50 的判定;21:15 的当前状态与 gate 判定见 **§6**。

| 判定 | 结论 |
|---|---|
| **R1 体检** | **NO-GO(部分通过,更接近完成)**:R1-1/2/3/7/8(#2/#3)/**12(完整 PASS)**/13(部分)有实测;按键、触摸、SD、IR、WS2812、电池万用表仍待补;NRF #1 失败未定性。**继续不写桥接/TFT 外壳。** |
| **R2 构建基线** | **GO(仅 Build)**:已对齐设备 8 MB 表,clean build 1,802,961/3,342,336=**53.9%**,余 1,539,375 B;sha256 不变。烧写仍需 R1 gate。 |
| **公开 Release** | **NO-GO 不变**:RF24(GPL-2.0-only)与 arduinoFFT(GPL-3.0)许可不兼容。 |

**下一步(顺序):** 用户回到设备旁 → R1-4 按键复测(或确认 touch-only)→ R1-5 触摸 →
R1-6 SD → R1-10 IR/R1-11 WS2812 → R1-12 BLE 手机 → R1-9 万用表 → 确认 NRF #1 实物 →
再评估 R2 分区/烧写。原固件已恢复,备份与回滚路径可用。

> **2026-12-05 21:15 更新:** 上述第 1–6 步已全部完成(§1.10/§1.11);当前只剩 R1-9 万用表、
> R1-8 已由 §1.13 定性(#1 正常);最小动作与 gate 判定见 **§6**。
> **21:30 更新:** R1-9 已改 **N/A**(无电芯),R1 gate = **GO(有条件)**,见 §1.14/§6。

## 6. 当前状态与 R1 gate(2026-12-05 21:15 定稿,21:30 改判 GO)

> §4/§4.1/§5/§5.1 是 13:45–13:50 的历史判定,保留不删;以本节为准。
> 21:30 按 §1.14 改判:电池 R1-9 = N/A(无电芯),R1 gate = GO(有条件)。

| 项 | 结论 |
|---|---|
| R1 分项 | R1-1…R1-13 全部 **PASS 或 N/A**(R1-9=N/A 无电芯;R1-13 基线 PASS,背景扫描并入 C3 共存证据) |
| R1 gate | **GO(有条件,21:30)**:caps = `nrf24=present(#2 tx weak)`、`battery=unsupported`、`sd=1mhz-mount`;**R3 可开工,桥接/TFT 外壳代码待 R3 规格评审通过** |
| R2 | **GO(仅 Build / 上机启动)**:8 MB 表 `firmware.bin` 1,800,912 / 3,342,336 = 53.9%;备份/恢复/烧写闸已实测(§1.7/§1.8/§1.9/§1.12);`div.yml` 已推送并 PASS(run 47525438290) |
| 公开 Release | **NO-GO**:RF24(GPL-2.0-only)× arduinoFFT(GPL-3.0),见 §5/`THIRD_PARTY_NOTICES.md` |
| 最小动作 | R3 规格评审(描述符 schema / caps / 契约);R1 已无剩余设备动作 |
