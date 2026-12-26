# 2026-12-26 · Flipper32 移植固件板载硬件反馈(H1–H4 实现 + 真机部分验证)

任务:按 [`02-plan.md`](../02-plan.md) P1.5「板载硬件反馈利用规划」实现 ESP32-DIV V2
板载 WS2812 RGB 链(GPIO1,实测 4 颗)、无源蜂鸣器(GPIO2)与屏幕 RSSI/信号强度反馈。
本轮完成代码、补丁、构建、主机测试与一轮真机验证;真机只接了 DIV 本体(原生 USB +
CP2102),**C3 对端未接入**,且**没有附照片/视频**,物理反馈为用户口头确认。

真机实测发现并修正两个问题:

1. 板级配置原写 `BOARD_WS2812_LED_COUNT 1`(仅驱动链上第 1 颗),用户现场确认板上
   共 4 颗 WS2812、仅 1 颗亮 → 改为 **4**;反馈层改用逐像素写入,前 N 颗 = 信号条。
2. `wlan_connect_view` 新加的 SSID 截断按字节循环,非 ASCII UTF-8 前缀会让
   `u8g2_GetUTF8Width()` 返回异常宽度 → 改为按完整 UTF-8 code point 截断。

## 实现范围

- **H1 统一反馈层**:`overlay/components/notification/hw_feedback.{c,h}`。
  - 复用 `furi_hal_light`(4 颗 WS2812)与 `furi_hal_speaker`(蜂鸣器分支);
  - 仅 1 个 **静态 FreeRTOS timer**(`xTimerCreateStatic`,`StaticTimer_t` 44 B 在
    `.bss`,100 ms = 10 Hz,现有 timer daemon);**无新增任务、无堆分配**
    (`test_hw_feedback.py` 源码守门);
  - 应用/射频回调只写原子状态(事件到期时间、RSSI、蜂鸣请求序号);timer 只在
    颜色/点亮颗数变化且未 suspend 时写 WS2812(逐像素 `set_pixel` + `refresh`);
  - 尊重 `furi_hal_light_is_ws2812_suspended()`(熄屏/浅睡)与关机锁;唤醒后强制
    重写一帧;
  - 与 notification 服务协调 WS2812 所有权:反馈激活期间 notification 的环境 LED/
    动画/空闲熄灯不写 WS2812;反馈结束回调通过消息队列恢复原环境 LED(已现场确认
    “红→信号条→回红”);
  - 蜂鸣器在 timer 上下文 `furi_hal_speaker_acquire(0)` 非阻塞取用,结束后自动
    stop/release;Stealth Mode 静音;其他模块占用扬声器时不抢;
  - 默认:`LED Both + Low(32/255)`,`Buzzer Off`;4 颗 LED 时前 N 颗点亮表示
    RSSI/能量条(1–4),RX/TX/Error/Success 事件按语义点亮。
- **H2 收发/活动指示**:
  - Sub-GHz:协议接收(按阈值 RSSI/RxDone)、Read RAW(接收/发射)、Frequency
    Analyzer(pair callback)、所有 `subghz_tx_start`、BruteForce
    `subbrute_worker` 成功启动 async TX;
  - NRF24:`nrf24_selftest` 每包 TX/RX、`scene_spectrum` 峰值 ≥40/125 时 RX、
    `scene_jam_activity_scan` 每轮有 RPD 命中时 RX;
  - IR:`infrared_signal_received_callback` RX、`infrared_tx_start`/`tx_send_once` TX;
  - BLE:Walk GAP 扫描、Tracker GAP 匹配广告(含 RSSI)、Spam 线程每包 TX、
    Tracker Geiger tick RSSI;
  - WiFi:Select Wifi 列表 RSSI、Live Scan 选中 AP RSSI、Smart Deauth 扫描/
    Monitor RSSI 与 Attack 线程 TX、SSID Spam tick TX、Network Deauth 线程 TX、
    Deauth All 攻击循环 TX、SAE Flood 循环 TX;Loader OOM 预检失败发 Error(红)。
- **H3 屏幕信号强度**:
  - header-only `overlay/components/gui/hw_feedback_ui.h`:4 柱 11×8 px RSSI/能量条
    (阈值 `-58/-70/-82 dBm`;无效值空基线),不新增帧缓冲;
  - `wlan_connect_view` 加 4 柱条 + UTF-8 安全截断(隐藏 SSID 仍为空,既有行为);
  - `wlan_live_scan_view` 列表加 4 柱条(保留数字);
  - `wlan_smart_deauth_view` 扫描行改用 4 柱条;
  - BLE Tracker/Walk/RACE 列表加 4 柱条并保留当前 RSSI 数字;
  - NRF24 频谱标题栏改为 `NRF24 Spec` + 能量条 + `Pk %3u` 实测峰值(保留 80 通道图);
  - Sub-GHz Frequency Analyzer 底部有信号时显示 `-XXdB`(保留 RSSI 图);
    Read RAW 右侧竖排标签有 RSSI 时显示 `-XXdBm`(保留原图/阈值线)。
  - 屏幕仍是 128×64 单色画布语义(实际 ILI9341 彩屏,颜色由 UI 调色板决定),强度条
    使用前景/反色,不伪造彩色读数。
- **H4 设置与持久化**:
  - Sound & Display 新增 `Feedback LED`(Off/Activity/Signal/Both)、
    `Feedback Level`(Low/Medium/High)、`Feedback Buzzer`(Off/Prompt/Signal);
  - `saved_struct` 存 `INT_PATH(".hw_feedback.settings")`(SD 优先,NVS 回退),
    magic `0x48` / version `0x01`,非法值回退默认;
  - 中文显示层补 10 条词条(状态灯/灯亮度/提示音/活动/信号/全部/低/中/高/提示),
    使用现有 547 字形;`zh-CN.tsv` 819→829 条。

## Build

- 上游 pin:`Bacondude117/Flipper32@e420310605410aa951ab03d65a410cc7aedb7277`。
- 沙箱 `/tmp/fzres/f32/f32` 上 `apply.sh` 后以
  `idf.py -B build_div_541 -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.esp32div" build`
  构建 **PASS**,无 error/undefined reference/新增文件 warning。
- 补丁 `patches/0001-esp32div-board.patch`:**116 files, +2434/-832, 297,408 B**,
  sha256 `3c6e4328e8e21cc261b977898ca944966e4c167fb57e45e5b713e5035ed20bca`;
  在 `git archive <pin>` 干净临时目录依次应用 `0001` → `0002-zh-localization.patch`
  → `overlay/` 通过;另在干净临时 checkout 连跑 `ALLOW_ANY_COMMIT=1 ./apply.sh` 两次,
  第一次 `applied 0001/0002`,第二次两条 `patch already applied`(幂等)。
- 最终镜像:`furi_esp32.bin` **3,051,264 B (`0x2E8F00`,48% of `0x5F0000`;51% free)**,
  sha256 `9deb7657e71d23ed87dd15e8abbb8b9ded104c067352a65d215ded5556ce4af4`。
  - 相对中文基线(3,045,696 B,`9c0af11e…f3b7`)增量 **+5,568 B**(反馈层、hook,
    设置 UI、10 条中文词条、4 颗 WS2812 逐像素渲染与 UTF-8 SSID 修正);
  - bootloader `3c550d5af6463d53b35f0b265a8873f940837971df41cc28b59713bde5251214`;
    partition-table `9170702b52423ec0ec06f98cb832e73d147b29bf04b47665c0b04574ddd5443e`;
  - 产物在 `~/DSH/Dev/rf-lab/div-flipper-artifacts/hw-feedback-2026-12-26/`
    (`furi_esp32.bin`/`bootloader.bin`/`partition-table.bin`/`SHA256SUMS`);
    未覆盖 `div-flipper-artifacts/furi_esp32.bin`(r4 基线)或中文证据产物。
- 段大小:`dram0.data` 28,212 B、`dram0.bss` 78,464 B(`s_timer_storage` 0x2c=44 B)、
  `flash.text` 2,215,394 B、`flash.rodata_noload` 12,320 B。
- 说明:本轮补丁同时含 round 5 的 3 处候选修复(RACE UUID `0x61`、Handshake 信道
  重设、Smart Deauth no-PSRAM 内存/启动顺序);Smart Deauth scan 本轮真机通过,其余
  两项未用 C3 重测。

## Host

- `python3 -m unittest discover -s firmware-flipper/tests -v` → **26 tests OK**
  (原 20 + `tests/test_hw_feedback.py` 6 项:overlay 存在、wireless/WS2812 4 颗链 +
  逐像素渲染、无 malloc/calloc/realloc/free/furi_thread_alloc/xTaskCreate、
  `xTimerCreateStatic`、设置持久化/LED 释放协调符号、notification 让出片段、
  RSSI 4 柱阈值单调)。
- `python3 firmware-flipper/tools/zh_l10n_gen.py --check` → `zh l10n OK: 829 entries`
  (547 个非 ASCII 字形不变)。

## Device

设备:`ESP32-S3` MAC `80:45:6b:43:c1:e4`,CP2102 `/dev/ttyUSB0` + 原生 USB;
**C3 未接入**。先整片备份并 verify:`~/DSH/Dev/rf-lab/div-backups/div-v2-pre-hw-feedback-2026-12-26.bin`
(16 MiB, sha256 `e2a78e4f83e97cd698c5d1737b322f0edb95ebf108677c62b3e73e92fd80469f`);
`flash_div.py flash-full` 写 bootloader/分区表/app + ota_data,`verify_flash OK`。
期间烧过 1-LED 中间镜像(`2eceb000…`)和 UTF-8 修正中间镜像(`bc060c18…`),最终
`9deb7657…` 已烧录并验证。

### 启动 / 日志

- 终版启动串口( [`2026-12-26-flipper-hwfb-boot.log`](2026-12-26-flipper-hwfb-boot.log) ):
  `FuriHalLight: WS2812 ring (4 LEDs) on GPIO1 initialized (RMT DMA)`;
  `HwFeedback LOAD ok: led=3 level=0 buzzer=0`;
  `SdUpload: listening on UART0 ... free=118936 largest=51200`。
- `hw_feedback.settings` 在 `/int/.hw_feedback.settings` 正常读写;日志见
  [`settings-save.log`](2026-12-26-flipper-hwfb-settings-save.log)、
  [`persist.log`](2026-12-26-flipper-hwfb-persist.log)。
- NRF24 自检(反馈开启期间):
  [`nrf24-selftest.log`](2026-12-26-flipper-hwfb-nrf24-selftest.log):
  `probe #1/#2/#3` 全 OK,4 组链路 `tx_ds=20/20 rx=20/20 match=20`,`result PASS`,
  `Free heap: 90832, min=85032`。
- Smart Deauth 扫描:
  [`smart-deauth.log`](2026-12-26-flipper-hwfb-smart-deauth.log):
  scan 3,375 ms,Ch1..Ch11 记录 RSSI(-29~-91),`Free heap: 64864, min=5368`,无 OOM
  (round 5 的 no-PSRAM 内存候选修复本轮真机通过 scan 场景;attack/monitor 未复测)。

### 设置 UI / 持久化(截屏)

- [`settings-sheet.png`](2026-12-26-flipper-hwfb-settings-sheet.png):Sound & Display
  中文界面下可见 `状态灯 全部`、`灯亮度 低`、`提示音 关`;新增项与既有菜单对齐、无截断。
- 通过 UI 把状态灯 全部→信号→活动→关、亮度 高→中→低、提示音 提示→关逐项保存
  (`SAVE ok: led=3/2/1/0 ... level=2/1/0 ... buzzer=1/0`);重启后 `LOAD ok` 值保持;
  恢复默认后重启为 `LOAD ok: led=3 level=0 buzzer=0`。
  截屏:[`off-sheet.png`](2026-12-26-flipper-hwfb-off-sheet.png)。

### 物理反馈(用户口头确认,无照片/视频)

测试时序(用户现场观察并回答):

1. **LED + 蜂鸣器激活**(1-LED 中间镜像,环境 LED 关,状态灯=全部/高,提示音=提示,
   连续 12 次 NRF24 自检):用户确认“**LED 和蜂鸣器都有**”。
2. **Off 静音/熄灭**(状态灯=关,提示音=关,连续 5 次 NRF24 自检):用户确认
   “**都不亮/不响**”。
3. **4 颗 WS2812 链 + 信号条 + 环境灯恢复**(终版 9deb…,环境 LED=红 100%,
   状态灯=全部/高,提示音=关):用户确认启动后“**4 颗都亮红**”;循环 3 轮 BLE
   Tracker 扫描(每轮 ~8 s)时确认“**有条状变化且能回红**”。

### 屏幕 RSSI/强度(截屏 + 日志)

- BLE Tracker:`Tracker (1)` AirTag `53:B2 -41` + 4 柱条
  ([`ble-tracker.png`](2026-12-26-flipper-hwfb-ble-tracker.png));
  BLE Walk:`BLE Scan (32)`,`-57/-81/-67/-96` 对应 4/2/3/1 柱
  ([`ble-walk.png`](2026-12-26-flipper-hwfb-ble-walk.png),
  [`ble-walk.log`](2026-12-26-flipper-hwfb-ble-walk.log));
  RACE:`RACE Detect (24)`,各设备带 RSSI 与柱条
  ([`race.png`](2026-12-26-flipper-hwfb-race.png))。
- WLAN Select Wifi:`Networks 6`,行显示 4 柱条 + 锁图标
  ([`wlan-scan.png`](2026-12-26-flipper-hwfb-wlan-scan.png),
  [`wlan-scan.log`](2026-12-26-flipper-hwfb-wlan-scan.log);隐藏 SSID 行原本即为空)。
- WiFi Live Scan:`501 6 -64 W2`、`TP-LINK_ 1 -72 W2`,选中行带柱条
  ([`wlan-live.png`](2026-12-26-flipper-hwfb-wlan-live.png))。
- Smart Deauth 扫描:通道号 + 4 柱条 + SSID + client 数
  ([`smart-deauth.png`](2026-12-26-flipper-hwfb-smart-deauth.png))。
- NRF24 Spectrum:`NRF24 Spec` + 能量条 + `Pk 33`,80 通道图保留
  ([`nrf24-spectrum.png`](2026-12-26-flipper-hwfb-nrf24-spectrum.png))。
- Sub-GHz Frequency Analyzer:底部显示 `-85dB` 与 RSSI 图
  ([`subghz-freqanal.png`](2026-12-26-flipper-hwfb-subghz-freqanal.png))。

### Soak

`device_soak.py --duration 300 --serial 80:45:6B:43:C1:E4`(全部 18 个内置应用循环启停 +
菜单/截屏 + RPC ping + UART0 日志):
**301.7 s,35 轮,70 次应用启动(每个应用 3–4 次),RPC 失败 0、短截屏 0、
错误日志 0;heap 启动最低 89,756 B、停止最低 84,792 B、首次启动 90,040 B、
最后停止 89,976 B**(见 [`2026-12-26-flipper-hwfb-soak300.json`](2026-12-26-flipper-hwfb-soak300.json)、
[`2026-12-26-flipper-hwfb-soak300.log`](2026-12-26-flipper-hwfb-soak300.log))。
30 min soak 未跑。

## Unverified

- **30 min soak 未跑**(本轮只跑了 300 s,见上;需要更长时间确认);
- **C3 对端相关路径未复测**:Sub-GHz 空口接收/回放/BruteForce 的 LED、BLE Spam
  TX、WiFi 定向/SSID Spam/Deauth All/SAE 的发射 LED、IR 学习/发射;RACE UUID 与
  Handshake 信道候选修复也未用 C3 复测;
- **NRF24 Spectrum 的峰值阈值 ≥40/125** 在本次截屏环境峰值 33 未触发反馈 LED,
  该场景的 LED 活动未实测;NRF24 自检/活动扫描路径另测;
- **Buzzer Signal 模式**未做听感/物理确认(只确认了 Prompt 响、Off 不响);LED
  Activity/Signal 模式的独立颜色语义未逐项物理确认;
- **熄屏/浅睡 suspend 自动熄灭**未现场确认(代码尊重 HAL suspend,未在真机熄屏时
  触发反馈观察);
- UTF-8 SSID 截断修正仅代码检查/主机编译通过,当前环境没有可用的非 ASCII SSID
  真机对照;隐藏 SSID 行为保持原样;
- 物理 LED/蜂鸣器验证是用户口头确认,没有照片或视频;4 颗 LED 的物理排列方向
  (哪一端为第 0 颗)未记录;
- 新设置仅验证了 SD `/int/.hw_feedback.settings` 的保存/重启加载与 NVS 回退代码路径,
  未测无 SD 卡场景。
