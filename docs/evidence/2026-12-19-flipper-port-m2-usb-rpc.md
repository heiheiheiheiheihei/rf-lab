# 2026-12-19 · Flipper 移植 M2:双 USB-C 原生 USB RPC 与无 PSRAM 内存修复

关联:[`../09-ref-flipper-port.md`](../09-ref-flipper-port.md) ·
[`../../firmware-flipper/README.md`](../../firmware-flipper/README.md) ·
[`2026-12-19-flipper-port-m1-bringup.md`](2026-12-19-flipper-port-m1-bringup.md)

状态:**Build PASS** · **Host PASS(16 tests)** · **Device PARTIAL**
(原生 USB qFlipper bridge / RPC 截屏流 / 按键注入 / 存储读写 / 内置应用启动与退回 /
BLE 按需开关均实测;实物屏幕目视、PCF/XPT2046、蜂鸣器/WS2812、空口射频、30 min soak 未验)

## 结论(先看)

1. **DIV V2 有两个 USB-C,M1 的判断需要更正**:① CP2102(UART0,`/dev/ttyUSB0`);
   ② ESP32-S3 原生 USB(GPIO19/20,USB-Serial-JTAG `303a:1001`,`/dev/ttyACM*`)。
   向原生口写 `qflipper\n` 后设备自行安装 TinyUSB composite `0483:5740`
   (HID+CDC+MSC),CDC 上可跑 qFlipper 风格 protobuf RPC —— 不需要 M5 改线。
2. **用主机工具 `firmware-flipper/div_rpc.py` 打通了程序化控制**:RPC ping/device_info、
   存储 list/info/read/write、128×64 framebuffer 截屏流、按键注入、`app_start`、
   `reboot` 全部通过;桌面/应用菜单/锁屏菜单/Sub-GHz Read/Infrared/NRF24 画面已读回 PNG。
3. **修掉两个无 PSRAM 内存缺陷**:
   - SD 海豚动画把每帧读入堆(实测动画帧 1,826–49,461 B),随机选到 `L1_Painting`
     (9,265 B) 或 `L1_Showtime` (32,448 B) 等大图会把启动堆打到 32–66 KB,导致
     LoaderMenu 栈分配/SubGHz worker stream buffer OOM;现按
     `BOARD_ANIMATION_FRAME_RAM_BUDGET = 4096` 限制,超预算回退内置 flash 动画
     `L1_Tv_128x47`。
   - BLE 栈(Bluedroid + serial profile)实测占 **~55.7 KiB**;DIV 默认关 BLE
     (`BOARD_BT_DEFAULT_DISABLED`),锁屏菜单 “Enable Bluetooth” 走既有 `bt_start_stack`
     按需开启并持久化。BLE 开着时不能同时跑 Sub-GHz 等重应用 + USB RPC。
4. **修 RPC 截屏流 OOM 崩溃**:堆耗尽时 `rpc_system_gui_start_screen_stream_process`
   对 `malloc` 结果直接写 `data->size`,实测触发 StoreProhibited(Guru Meditation);
   现在分配失败返回 `PB_CommandStatus_ERROR`,不再解引用 NULL。

## Build

- ESP-IDF **v5.4.1** + `firmware-flipper/build_div.sh`(沙箱 `~/esp/esp-idf-v5.4.1`,
  `-B build_div_541 -DFLIPPER_BOARD=esp32div`)。
- 最终镜像:`furi_esp32.bin` **2,611,952 B(0x27DAF0)= 42.0% / 0x5F0000 槽**,
  sha256 `a36a867c2e3c833d53321df15d630034540c3f02d78ec72a8059b95642fb9b12`
  (已同步到 `~/DSH/Dev/div-flipper-artifacts/` 与 `SHA256SUMS`)。
- `bootloader.bin` 20,848 B sha256 `3c550d5a…1214`;`partition-table.bin` 3,072 B
  sha256 `9170702b…443e`;`ota_data_initial.bin` 8,192 B sha256 `7d2c7ac4…c62f`。
- 静态 RAM(map):`.dram0.bss` 67,448 B、`.dram0.data` 27,332 B、`.iram0.text` 96,667 B
  (与 M1 相同)。启动 heap:`heap_init` 217+21+32+7 KiB。
- 相对 M1 的固件改动(overlay + patch,`apply.sh` 幂等):
  `board_esp32div.h`(动画帧预算 4 KiB、BLE 默认关、原生 USB 注释修正)、
  `animation_storage.c`(帧预算 + `calloc` 帧指针数组,防失败释放未初始化指针)、
  `btshim/bt_settings.c`(首次默认 enabled=false)、
  `qflipper_bridge.c`(bridge/session/stream 堆水位日志;RPC RX chunk 2 KiB→1 KiB)、
  `rpc_gui.c`(流堆日志 + 截屏流分配失败返回错误)。
- 设备烧录:`write_flash 0x10000 furi_esp32.bin` + 硬复位(分区表/otadata 沿用 M1
  16 MB 双 OTA 表;`.bt.settings` 在 SD `/int` 上,已写 enabled=0)。

## Host

```bash
python3 -m unittest discover -s firmware-flipper/tests -p 'test_*.py'
# Ran 16 tests ... OK(原 10 个 flash_div 测试 + 新增 6 个 div_rpc protobuf 编解码测试)
python3 -m py_compile firmware-flipper/div_rpc.py   # OK
```

`div_rpc.py` 不依赖 google.protobuf:手写 varint/长度前缀帧,`start_rpc_session\r`
握手后收发 delimited `PB_Main`;支持 `ping/info/lock/screen/key/app/ls/cat/reboot`
及库 API(`storage_read` 按 `has_next` 拼 512 B 分块、`storage_write`)。

## Device(实测)

设备:`/dev/ttyUSB0` = CP2102 控制台(115200,完整日志见
[`2026-12-19-flipper-port-m2-console.log`](2026-12-19-flipper-port-m2-console.log));
原生 USB 口在 USJ 与 composite 间切换时会重新枚举,`ttyACM0`/`ttyACM1` 都出现过
(工具按 `/dev/serial/by-id/` 动态解析)。

### 1. 两个 USB-C 与 qFlipper bridge

| 观测 | 结果 |
|---|---|
| 启动枚举 | CP2102 `10c4:ea60` + Espressif USJ `303a:1001`(serial `80:45:6B:43:C1:E4`)同时在线 |
| USJ 发 `qflipper\n` | 串口回 `qflipper: starting bridge\r\n`;控制台 `[Desktop] Starting qFlipper bridge` |
| 切 composite | 重枚举为 `0483:5740`(by-id `usb-Flipper_Devices_Inc._Spark_FZESP32-if01`),控制台 `TinyUSB Composite installed: vid=0483 pid=5740 (HID + CDC)` |
| RPC 握手 | 打开 CDC(DTR↑)收到 `\r\n\r\n>: `;发 `start_rpc_session\r` 回显并开后 RPC session |
| 自动退出 | 关端口 3 s 后 `host gone for 3000 ms — leaving qFlipper mode` → `Composite uninstalled, USB-Serial-JTAG restored`,by-id 回到 `Espressif_USB_JTAG` |
| 重新拉起 | 设备显示空闲时 USJ 轮询停止;工具先经 USJ 复位(USB_UART_CHIP_RESET)再发 `qflipper\n`,可自动恢复 |
| RPC `reboot`(mode=OS) | 串口 `[FwOta] rebooting`;重启后回到 USJ(`BT disabled`,heap 见下) |

### 2. RPC 功能(最终固件 `a36a867c`)

```
ping -> b'hello'
device_info: firmware_version=2.3.5, firmware_esp32_board=esp32div,
             firmware_esp32_version=2.3.5, hardware_name=Spark,
             protobuf_version=0.25, radio_alive=true
app_lock_status -> False
storage_info /ext -> total=15,913,189,376  free=15,832,670,208
storage_list /ext -> 27 entries; /int -> 5 entries
storage_read /ext/README.md -> 4,365 B(与 sdcard.zip 内文件一致)
storage_read/write /int/.bt.settings -> 9 B,读写字节一致
app_start subghz / infrared / nrf24 -> status 0
```

- **截屏流**:每帧 1,024 B(128×64 1bpp),`orientation=0`;控制台显示窗口提交
  `avg=58 ms max=111 ms over 60 frames`(≈17 fps,含 SD/SPI 争用)。回读 PNG 已验:
  Desktop(`Take the red pill`,内置回退动画)、应用菜单(Settings/Apps/Sub-GHz)、
  Sub-GHz 菜单(Read/Read RAW/ProtoPirate/WM-Burst)、Sub-GHz `Read` 扫描页
  (`Ext / Mod: AM650 / Fixed scan… / 433.92 MHz 00/55 / Config`)、
  Infrared 菜单(Universal Remotes/Learn New Remote/Saved Remotes/Infrared Settings)、
  NRF 2.4GHz 菜单(Spectrum Analyzer/Jammer/MouseJacker)、锁屏菜单
  (`Enable Bluetooth / Enable WiFi / Disable qFlipper`)。
  截图:[desktop](2026-12-19-flipper-m2-desktop.png) ·
  [menu](2026-12-19-flipper-m2-menu.png) ·
  [subghz-menu](2026-12-19-flipper-m2-subghz-menu.png) ·
  [subghz-read](2026-12-19-flipper-m2-subghz-read.png) ·
  [infrared](2026-12-19-flipper-m2-infrared.png) ·
  [nrf24](2026-12-19-flipper-m2-nrf24.png) ·
  [lock-bt-off](2026-12-19-flipper-m2-lock-bt-off.png) ·
  [lock-bt-on](2026-12-19-flipper-m2-lock-bt-on.png)。
- **按键注入**:`PRESS/SHORT/RELEASE` 序列由 RPC 发布到 `RECORD_INPUT_EVENTS`;
  控制台 `[DMAIN] key=4 type=2 dummy=0`(OK)确认到达 Desktop view;OK 开菜单、
  BACK 回桌面、Sub-GHz Read 下 BACK 回菜单再 BACK 退回桌面(`App returned: 0`)。
- **应用生命周期**:Sub-GHz 启动加载 63 个协议解码器 + SubBrute worker,退出后
  `Loader App returned: 0`;Infrared 启动 3 个线程(Infrared/InfraredTask/InfraredWorker);
  NRF 2.4GHz 启动(4 KiB 栈)均可进出,无 panic/assert(最终日志 0 处)。

### 3. 内存水位(最终固件,串口 heap 日志;单位 B)

| 阶段 | free | largest |
|---|---|---|
| 启动后 SdUpload(动画加载前) | 126,920 | 57,344 |
| 桌面就绪 / bridge 启动前(动画回退后) | 123,364 | 57,344 |
| qFlipper bridge 安装 composite 后 | 110,156 | 45,056 |
| RPC session 打开(桌面) | 96,840 | 34,816 |
| 截屏流开始(桌面) | 89,912 | 31,744 |
| 应用菜单打开 + 截屏流活动 | 66,044 | 31,744 |
| 菜单关闭 / 回到桌面(无流) | 96,708 | 34,816 |
| Sub-GHz 启动完成(无流) | 30,288 | 22,528 |
| Sub-GHz + 截屏流活动 | 23,972 | 16,384 |
| Sub-GHz 退出、RPC 会话关闭 | 96,828 | 34,816 |
| 关闭端口 3 s、bridge 停止(回到 USJ) | 120,084 | 45,056 |
| Infrared 启动 / +流 | 54,428 / 48,104 | 31,744 |
| NRF 2.4GHz 启动 / +流 | 86,968 / 80,676 | 31,744 |

### 4. 实测到的两个内存问题与修复对照

**动画帧 RAM**:扫描 `sdcard.zip` 的 `dolphin/L*` 帧总大小:最小 `L1_Waves_128x50`
1,826 B,最大 `L3_Freedom_2_dolphins_128x64` 49,461 B;`L1_Painting_128x64` 9,265 B、
`L1_Showtime_128x64` 32,448 B。修复前一次启动选中 `L1_Showtime` 时
`start-before free=32,692`,随后打开应用菜单在 `xTaskCreateStaticPinnedToCore`
(`LoaderMenu` 8192 B)触发 assert,启动 SubGHz 在 `SubGhzWorker` stream buffer 处
触发同一 OOM assert。修复后选中超预算动画日志:

```
[W][AnimationStorage] Animation 'L1_My_dude_128x64' needs 4700 B frames > budget 4096 B, using fallback
[E][AnimationStorage] Load '/ext/dolphin/L1_My_dude_128x64/frame_5.bm' failed, 128x64, size: lu
[E][AnimationManager] Can't upload animation described in manifest: 'L1_My_dude_128x64'
[I][AnimationManager] Select 'L1_Tv_128x47' animation
```

(`size: lu` 是既有 `%llu` 在 newlib nano 下的日志格式缺陷;同帧 `calloc` 修正避免失败
路径 `free()` 未初始化帧指针。)最终 build 在 BLE 关时启动 free = 126,920。

**BLE 栈**:同一中间构建(最终构建前;BLE 代码相同,仅 RPC/SubGHz 缓冲与死代码清理不同),
BLE enabled=1 启动 `SdUpload free=71,152`,enabled=0 为 `126,888`(差 55,736 B);
锁屏菜单点 OK 开 BLE 后会话内 `stream-start-pre` 从 99,088 降到 43,284(−55,804 B),
BLE profile/advertising 日志齐全,`.bt.settings` 自动写回 `190001000000000001`。把 `.bt.settings` 写回全 0(9 字节
`19 00 00 00 00 00 00 00 00`)并 RPC 重启后回到 `BT disabled in settings`。BLE 开着时
Sub-GHz + RPC 流仍会 OOM;因此 DIV 默认 `BOARD_BT_DEFAULT_DISABLED=1`,需要 BLE 时
在锁屏菜单按需开启(或让 BLE 应用 `bt_profile_start` 触发 `bt_radio_claim→bt_start_stack`)。

## Unverified / 未做

- **实物屏幕**:已验 RPC 128×64 framebuffer 内容方向/文字正确;ILI9341 实物方向/颜色/
  背光/帧率仍需人眼确认。
- **PCF8574 五键 / 长按 SELECT=Back / XPT2046 手势**:RPC 注入验证的是输入总线与 GUI,
  没有按压物理按键/触摸;`target_input.c` 的轴方向/阈值待校。
- **蜂鸣器 GPIO2 / WS2812 GPIO1**:初始化日志有,未听/末看。
- **射频空口**:Sub-GHz `Read` 场景启动(433.92 MHz / AM650 扫描画面)与应用初始化
  通过,但未用第二台设备做 315/433.92 收发闭环;IR/NRF24 只到应用可达,未空口。
- **BLE 主机连接**:仅验证按需启动与广播日志;无主机蓝牙适配器/手机配对。
- **USB HID / MSC / BadUSB / U2F / qFlipper 桌面客户端**:composite 描述符含 HID+MSC,
  本次只验 CDC RPC;`div_rpc.py` 是自研子集,不保证与官方 qFlipper 全部命令兼容。
- **OOM 错误路径**:`rpc_gui.c` 空指针防护按代码审查添加(返回 `ERROR`),未刻意造 OOM
  复测该分支。
- **外部 `.fap` / mJS / 30 min soak / WiFi** 未测;NFC、I²S、iButton、RDM6300 为硬件缺口;
  GPL-3.0 合规与第三方 Notice 清理未做。
