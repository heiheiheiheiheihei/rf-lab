# 2026-12-20 · Flipper 移植 P0:范围裁剪 / 无 PSRAM 内存保护 / RF Spectrum / NRF24

关联:[`../09-ref-flipper-port.md`](../09-ref-flipper-port.md) ·
[`2026-12-20-flipper-capability-matrix.md`](2026-12-20-flipper-capability-matrix.md) ·
[`../02-plan.md`](../02-plan.md) §5.10 · 前序证据
[`2026-12-19-flipper-rf-c3-followup.md`](2026-12-19-flipper-rf-c3-followup.md)

状态:**Device PASS(自动可测项)**;人工在场项(触屏校准、长按 Back 手感、蜂鸣器/WS2812、
空口对端)仍留待下一批。

本轮(修前)固件:`furi_esp32.bin` **2,610,944 B / `0x27D700`**(41.94% of `0x5F0000` 槽),
sha256 `1d03b912e97b7805a10bb43c783c7ccb221609e3db25601f0a04db321e8bf510`
(ESP-IDF v5.4.1,`FLIPPER_BOARD=esp32div`;产物副本与 `SHA256SUMS` 在
`~/DSH/Dev/rf-lab/div-flipper-artifacts/`)。首轮 30 min soak 暴露 JS Runner 退出视图
释放竞态后,补齐 `applications/system/js_app/js_app.c` 的 4 行释放顺序修复并重编为终版
`4fb52f2ce6ef401a1ffe4b0fd8219b3e07afe73a0bcbdfadeec121f64fd2f458`(同尺寸;§1–§5
的 UI/内存/射频测试在修前固件完成,差异仅 `js_app.c`;终版专项压力、30 min soak 与
Sub-GHz 复测见 [`2026-12-20-flipper-p0-soak30.md`](2026-12-20-flipper-p0-soak30.md))。
overlay/patch 已用 clean clone + `apply.sh` 验证可复现(overlay 一致、patch 逐字节一致)。设备:`/dev/ttyUSB0`(CP2102 日志)+
原生 USB RPC(`--serial 80:45:6B:43:C1:E4`);对端 C3 YS-RF34DL 在 `/dev/ttyACM1`。

## 1. 范围拍板落地(2026-12-19 操作者口径)

### 1.1 无硬件应用不编译/不进菜单

`fam_config.py` 已排除 NFC、`lfrfid`、`streaming`;`gpio` / `lfrfid` 本就注释;
`ibutton` / `onewire` 从不进入 `APPS`;`u2f` 仅 `_boards_with_u2f` 启用。主菜单实测只有
Settings / Apps / Sub-GHz / Infrared / NRF 2.4GHz / Bluetooth / Bad USB / Clock,
没有 NFC/125 kHz/iButton/GPIO/Streaming 假入口。

### 1.2 无电池板隐藏假电量 UI(`BOARD_HAS_BATTERY 0`)

V2 无电芯/无电量计(`BATTERY_ADC=UINT16_MAX`,`BOARD_POWER_SKIP_I2C=1`),此前
`furi_hal_power_get_pct()` 返回 100 导致桌面状态栏固定显示 `100`。改动:

- `components/furi_hal/boards/board_esp32div.h`:`#define BOARD_HAS_BATTERY 0`;
- `applications/services/power/power_service/power.c`:无电池时不创建/不启用/不更新
  状态栏 battery viewport;
- `components/loader/loader_menu.c`:Interface → Status Bar 去掉 **Battery Icon** 项
  (并去掉对应死代码;Status Bar 首项变为 Show Clock);
- `applications/settings/power_settings_app/scenes/power_settings_scene_start.c`:
  Power 菜单去掉 **Battery Info** 与 **Limit Charge**,并对无电池板的 Reboot/Power OFF
  索引做偏移(实测可点);
- `applications/settings/interface_settings/interface_settings_app.c`:同步隐藏 Battery
  Icon(RPC/独立入口场景)。

修改前基线(桌面状态栏固定 100%):[`p0-baseline`](2026-12-19-flipper-p0-baseline.png)。
实测截图:桌面无电量图标 [`desktop-nobatt`](2026-12-20-flipper-p0-desktop-nobatt.png)、
Interface→Status Bar 无 Battery Icon [`statusbar`](2026-12-20-flipper-p0-statusbar.png)、
Power 菜单首项 Reboot [`power`](2026-12-20-flipper-p0-power.png)。

### 1.3 隐藏因缺 `wlan` 应用而死的菜单入口(`BOARD_HAS_WLAN_APP 0`)

实测旧入口会直接报错(例如锁屏 Web-Filesystem → `[LDR] start_by_name name='wlan'` →
`Application "wlan" not found`),`wlan` 应用因无 PSRAM 未编入:

- Settings 去掉 **Update Firmware**(其回调是 `loader_start("wlan","update")`);
- 锁屏菜单去掉 **Web-Filesystem**(同一 `wlan` 启动);
- 保留 Enable/Disable WiFi(WiFi 服务实测可把 STA 真的拉起来,见 §1.4)、
  qFlipper、USB-Storage、Mesh Clients(未验)。
- 设置列表实测:About / Bluetooth / Spoofing Options / Passport / Power / Storage /
  Desktop / Sound & Display / Interface [`settings`](2026-12-20-flipper-p0-settings.png);
  锁屏菜单 [`lockmenu`](2026-12-20-flipper-p0-lockmenu.png)。

### 1.4 已确认保留的功能

锁屏 `Enable WiFi` 启动日志:`WlanHal: Worker started` → `WiFi started (STA)` →
`WiFi started (light sleep inhibited)`,RPC 仍可 ping(`heap[stream-stopped]: free=48,036`
with RPC,2026-12-20 前次实测;构建 `c286032e`);随后 `Disable WiFi` 停止 STA 并恢复
BT 默认路径(会启动 BLE,这是原有逻辑)。`Enable Bluetooth`/关闭另见 §2.3。

## 2. 无 PSRAM 内存保护(启动前预检 + 错误弹窗 + 释放)

### 2.1 发现的根因:loader 菜单在应用启动时仍占用 ~24 KB

旧流程从主菜单启动应用时 loader menu(`LoaderMenuApp` 视图/FAP 表/菜单对象)仍活着,
免费堆(带 RPC 会话)从 ~95.9 KB 降到 ~71.4 KB。实测在 BLE off + RPC + 菜单打开时启动
Sub-GHz(阈值检查前)会导致:
`E dma_utils: esp_dma_capable_malloc(181): Not enough heap memory` →
`FuriHalSd: SD read failed: ESP_ERR_NO_MEM` → Sub-GHz 线程卡死 →
`task_wdt: Task watchdog got triggered`。因此仅靠阈值拒绝不够,必须先释放菜单。

改动(`components/loader/loader_menu.c`):

- 选中应用时不再同步启动,而是保存 `pending_launch` 并 `view_dispatcher_stop()`;
- 菜单线程 `view_dispatcher_run()` 返回后先 `loader_menu_app_free(app)` 释放菜单
  (~24 KB),再在菜单线程调用 `loader_start_with_gui_error()` 启动应用,最后才
  `closed_cb` 通知 loader 释放菜单线程;
- 启动失败/OOM 的错误弹窗在菜单线程显示,不阻塞 loader 线程(否则
  `loader_is_locked()` 等请求会被卡住,RPC 会超时);
- 启动后返回桌面(Flipper 语义),不再回到菜单。

实测:GUI 主菜单启动 Sub-GHz `Starting Sub-GHz (stack=8192, free=86584, largest=31744)`
(最终固件综合验证;菜单关闭前约 71 KB),应用正常运行并退出;不再出现 SD DMA OOM/看门狗。
GUI 启动截图 [`gui-subghz`](2026-12-20-flipper-gui-subghz.png)。

### 2.2 启动前预检(loader 实际实现 `components/loader/loader.c`)

`loader_do_start_by_name()` 在启动内置应用前检查内部空闲堆,不足直接返回错误并弹出
**Out of Memory / Not enough free RAM to start this app.** 对话框,不启动应用:

| 应用 appid | 最低空闲堆 | 依据 |
|---|---|---|
| `subghz` | 68 KiB(69,632 B) | 实测占用 ~65.9 KB(启动 95,912 → 菜单态 30,012);留余量 |
| `infrared` | 48 KiB(49,152 B) | 实测占用 ~41.5 KB(95,660 → 54,168;Bt/SD 抖动余量) |
| `ble_spam` | 42 KiB(43,008 B);BLE 栈已运行时 `8 KiB + stack` | 实测 BLE off 时占用 ~35.6 KB |
| `archive` | 26 KiB(26,624 B) | 实测占用 ~20.8 KB |
| `bad_usb` | 24 KiB(24,576 B) | 实测占用 ~17.2 KB |
| `js_app` | 20 KiB(20,480 B) | 实测占用 ~14.8 KB |
| `desktop_settings` | 16 KiB(16,384 B) | 实测占用 ~11.3 KB |
| 其它内置应用 | `8 KiB + stack_size` | 小应用基线余量 |

实测(最终固件)打开 BLE 后(heap 约 40 KB,锁屏/桌面态)RPC 状态与 GUI 菜单启动
Sub-GHz 均被拒绝:`Out of Memory: free=30884 required=69632 app=subghz`;弹窗
[`oom-dialog`](2026-12-20-flipper-oom-dialog.png) 显示清晰;RPC `ping`/`app_lock_status`
在弹窗期间仍正常响应,`BACK` 关闭弹窗后回桌面、应用未启动;同状态下启动 Clock 成功
(降级仍可用)。RPC `app_start("subghz")` 返回非 0 status(16,`ERROR_APP_CANT_START` 语义)。

同时修复 loader 的 nano-printf 堆日志:`Application stopped. Free heap: %u, min=%u`
与 `Starting <name> (stack=..., free=..., largest=...)` 现在可用于水位记录。

### 2.3 BLE 关闭时真正释放协议栈内存

原 `bt_handle_set_settings(enabled=false)` 只停广播不释放控制器/Bluedroid
(约 55 KB 常驻)。改为在 `components/btshim/btshim.c` 禁用时调用
`bt_handle_stop_stack()`:

- 锁屏开启 BLE:`.bt.settings = 190001000000000001`,日志 `BLE stack started`,
  `heap[stream-stopped]: free=40,900`(RPC 在,from ~96 KB 基线);
- 锁屏关闭 BLE:`.bt.settings = 190000000000000000`,日志 `bt_apply_settings: enabled=0`
  → `BLE stack stopped`,`heap[stream-stopped]: free=96,348`;
- 开机默认仍 BLE 关(`BOARD_BT_DEFAULT_DISABLED 1`)。

### 2.4 21 个内置应用扫测(本轮)

`firmware-flipper/device_soak.py` 的同源 RPC 扫测(独立脚本,见
[`app-sweep.log`](2026-12-20-flipper-p0-app-sweep.log)),每个应用
`app_start → 截屏 → BACK → 解锁`,全部无 E/panic/assert:

| 应用 | 启动前 free | 运行中 free(stream-stopped) | 退出后 free |
|---|---:|---:|---:|
| Sub-GHz | 95,912 | 30,012 | 95,848 |
| Infrared | 95,660 | 54,168 | 95,848 |
| NRF 2.4GHz | 95,780 | 86,792 | 95,848 |
| Bluetooth(ble_spam) | 95,780 | 60,144 | 95,848 |
| Bad USB | 95,780 | 78,528 | 95,848 |
| Clock | 95,768 | 90,616 | 95,836 |
| Archive | 95,780 | 74,932 | 95,848 |
| About | 95,780 | 89,456 | 95,848 |
| BT settings | 95,660 | 88,596 | 95,848 |
| Spoofing Options | 95,772 | 88,260 | 95,848 |
| Passport | 95,780 | 90,844 | 95,848 |
| Power settings | 95,776 | 88,056 | 95,848 |
| Storage settings | 95,772 | 88,400 | 95,848 |
| Desktop settings | 95,772 | 84,420 | 91,324 |
| Sound & Display | 95,768 | 88,588 | 90,664 |
| Interface settings | 95,772 | 89,164 | 95,848 |
| JS Runner | 95,780 | 80,944 | 95,848 |
| OTA Updater | 95,768 | 89,780 | 95,836 |
| Example: Number Input | 95,636 | 89,400 | 95,836 |
| Example: Apps Data / Assets | 95,652 | 立即退出 | 95,848 |

全程最低堆 `min=22,544`(由 Sub-GHz 加载期间形成,带 RPC 截屏流);退出后 free
稳定回到 ~95.8 KB(Desktop/Notification 设置页回写后略低,无泄漏迹象)。

## 3. RF Spectrum:无 PSRAM 内部 RAM 条带渲染(修复“Unable to start”)

旧实现 `subghz_spectrum.c` 只从 `MALLOC_CAP_SPIRAM` 分配 153,600 B 全屏 fb + wf;
本板 PSRAM=0 必失败。改为**无全屏帧缓冲**:

- `WF_ROWS_MAX 32` → `wf` 4,096 B(内部 RAM,32 行拉伸覆盖瀑布区);
- `STRIPE_H 4` → DMA 条带 `320×4×2 = 2,560 B`;
- 渲染时逐条带 compose 到 `stripe` 再 `furi_hal_display_draw_rgb565`,不再分配 153 KB fb;
- 线程栈各 4,096 B;分配失败仍返回 false → 场景显示明确错误(不崩溃);
- 修复 Back 双重处理:输入回调不再自己发 Back 自定义事件(原实现同时让
  ViewDispatcher 处理 BACK,导致一次返回把 Sub-GHz 整个退出);现在 BACK 从
  RF Spectrum 返回 Sub-GHz 菜单(截图 [`spectrum-back`](2026-12-20-flipper-spectrum-back.png))。

最终固件实测日志:

```text
[SubGhzSpectrum] RF Spectrum starting: 320x240, wf=4096 B, stripe=2560 B,
  internal free=23720 largest=15872
[SubGhzSpectrum] RF Spectrum running: free=11108 largest=7168
[SubGhzSpectrum] First sweep: center=315000000 span=6000000 rssi[0]=-77
[Loader] Application stopped. Free heap: 95404, min=10508
```

即:启动前空闲 30,148(带 RPC 的 Sub-GHz 菜单态)足够;运行中仍余 11,108 B;
首扫收到真实 RSSI;退出后堆回到 95,404 B;无 panic/错误,返回菜单正确。

## 4. NRF24:三模块 CSN 争用修复(#1 重新可用)

旧固件 `NRF 2.4GHz → Spectrum Analyzer` 日志 `[W][Nrf24Spectrum] NRF24 probe failed`,
界面显示 “NRF24 not found / Hardware fault?”。根因与旧研究一致(V2 盾牌三颗 NRF24
共用 SPI3,冷启动时另外两颗 CSN 悬空可能拉低并驱动 MISO)。`board_esp32div.h` 新增:

```c
#define BOARD_NRF24_EXTRA_DESELECT 1
#define BOARD_PIN_NRF24_CSN2 48   /* #2 */
#define BOARD_PIN_NRF24_CE2  47
#define BOARD_PIN_NRF24_CSN3 21   /* #3, shared with IR RX21 / TX14 */
#define BOARD_PIN_NRF24_CE3  14
```

`applications/main/nrf24/nrf24_hw.c` 在 `nrf24_hw_init()` 先把 #2/#3 CSN 拉高、CE 拉低,
`nrf24_hw_deinit()` 退出时把 14/21 恢复为模拟输入供 IR 使用。

最终固件实测:NRF24 Spectrum Analyzer 启动后无 `probe failed`,界面显示 0–40 通道
活动柱([`nrf24-spectrum`](2026-12-20-flipper-nrf24-spectrum.png));退出后立即启动
Infrared → Universal Remotes(TVs/Audio/Projectors/LEDs)正常
([`ir-universal`](2026-12-20-flipper-ir-universal.png)),无错误。NRF24 空口收发仍需
第二颗 NRF24 对端(本移植仅把 #1 作为收发通道;#2/#3 只做去选通)。

## 5. Sub-GHz 自动化功能补测(无需人工)

- **Playlist**:SD 创建 `/ext/subplaylist/p0_playlist.txt`(两行 `sub:` 指向
  `/ext/subghz/rf_c3_433.sub` 与 `rf_c3_315.sub`,由 RPC 写入)。Sub-GHz → Playlist →
  选择文件 → OK 开始;C3 串口收到:
  `RX id=1 band=433M code=5555034A`,
  `RX id=21 band=315M code=5555034A`。退出后 free 恢复。
- **Jammer**:Sub-GHz → Jammer,OK 开始/再 OK 停止;屏幕从 Start→Stop 且波形图填充,
  日志 `SubGhzJammer: Jamming on 315000000 Hz`、退出 `Jammer stopped`;未测对其它接收机的
  压制效果(只有 C3 固定码模块,无频谱/接收对端同时观测)。
- **Bruteforce**:菜单可达并显示 `Sub-GHz BruteForcer 4.0` 攻击列表
  (CAME 12bit 330/433/868MHz 等);启动/退出 0;攻击发射未验。
- **Read RAW 433.92(终版固件追加)**:Config 切 433.92 AM650 → Read RAW 捕获 C3
  `SEND 1` → 保存 `RAW_oh_no_habar.sub`(24,611 B,5,052 samples / 7,968.5 ms)→ Saved
  载入回放 → C3 收到 `RX id=1 band=433M code=5555034B`;详见
  [`2026-12-20-flipper-readraw-433.md`](2026-12-20-flipper-readraw-433.md)。
- **RF Spectrum**:见 §3。

## 6. 30 分钟 soak + 堆最低水位(首轮暴露 JS 竞态并修复,终版通过)

首轮 30 min soak(修前固件 `1d03b912`)在 1298.1 s 崩溃:JS Runner 文件浏览器退出后
`js_app_free()` 先释放 console/loading view 再从 `ViewDispatcher` 摘除,GUI 并发重绘访问
已释放 view(非法 MMU 地址 `0x43cb3074`,CacheError 0x47)。修复为先 `view_dispatcher_remove_view`
再 `view_free`,重编终版 `4fb52f2c…f458`。

- **专项回归**:80 轮 JS Runner 打开/关闭(+截屏流),0 失败,80 次正常返回桌面,
  0 panic/ViewPort lockup(286.2 s;日志 `2026-12-20-flipper-p0-js-stress.log`)。
- **终版 30 min soak**:201 轮 / 402 次应用启动 / 50 次菜单检查,RPC 失败 0、短截屏 0、
  日志错误 0;heap 启动最低 **95,652 B**、停止最低 **90,688 B**;末次 `ping` 正常。
- 完整细节/原始日志/崩溃 coredump 解码见
  [`2026-12-20-flipper-p0-soak30.md`](2026-12-20-flipper-p0-soak30.md)、
  [`2026-12-20-flipper-p0-soak30.log`](2026-12-20-flipper-p0-soak30.log)、
  [`2026-12-20-flipper-p0-soak30.json`](2026-12-20-flipper-p0-soak30.json)。

## 7. 边界与未验(本轮不写成“已上机”)

- RF Spectrum 的实际画面已通过日志首扫 + 退出堆验证,但 RPC 128×64 截屏流不抓
  direct-draw 彩色画面,需下一批现场目视确认显示效果;
- IR 灯空口、NRF24 空口、BLE 广播/配对、BadUSB/U2F/USB-Storage 主机侧、WiFi
  应用(仅服务开关)、Playlist/Jammer 实效仍需人工/对端;
- 触屏 XPT2046、长按 SELECT=Back 手感、蜂鸣器/WS2812 仍需实物下一批确认;
- 本轮未改旧 `docs/evidence/2026-12-19-*` 值。

## 证据文件

- 日志:[`p0-verify.log`](2026-12-20-flipper-p0-verify.log)(修前固件综合验证)、
  [`p0-app-sweep.log`](2026-12-20-flipper-p0-app-sweep.log)(21 应用扫测)、
  [`p0-soak30-crash.log`](2026-12-20-flipper-p0-soak30-crash.log) /
  [`p0-soak30-coredump.txt`](2026-12-20-flipper-p0-soak30-coredump.txt)(首轮崩溃与解码)、
  [`p0-js-stress.log`](2026-12-20-flipper-p0-js-stress.log)(80 轮专项)、
  [`p0-soak30.log`](2026-12-20-flipper-p0-soak30.log) /
  [`p0-soak30.json`](2026-12-20-flipper-p0-soak30.json)(终版 30 min soak)、
  [`p0-subghz-extra.log`](2026-12-20-flipper-p0-subghz-extra.log)(终版 Playlist/Jammer/Bruteforce 复测)、
  [`2026-12-20-flipper-readraw-433.md`](2026-12-20-flipper-readraw-433.md)(Read RAW 433.92 捕获/保存/回放)。
- 截图(均在本目录):`2026-12-20-flipper-p0-desktop-nobatt.png`、`-settings.png`、
  `-statusbar.png`、`-power.png`、`-lockmenu.png`、`-gui-subghz.png`、
  `-oom-dialog.png`、`-spectrum-back.png`、`-nrf24-spectrum.png`、`-ir-universal.png`。
- 能力矩阵:[`2026-12-20-flipper-capability-matrix.md`](2026-12-20-flipper-capability-matrix.md)。
