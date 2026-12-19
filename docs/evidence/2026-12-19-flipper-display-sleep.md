# 2026-12-19 · Flipper 移植:空闲熄屏变全白(背光旁路)与黑帧休眠修正

关联:[`../09-ref-flipper-port.md`](../09-ref-flipper-port.md) ·
[`../../firmware-flipper/README.md`](../../firmware-flipper/README.md) ·
[`2026-12-19-flipper-physical-confirm.md`](2026-12-19-flipper-physical-confirm.md)(上一版实物确认)

状态:**Build PASS** · **Host PASS(16 tests)** · **Device PARTIAL**
(已烧录并通过启动/30 s 空闲转换日志;实物"休眠变黑 + 按键恢复"待用户现场确认)

## 现象

用户报告:横屏固件(sha256 `114f9cef…`)一段时间不操作后屏幕变成**全白色**,
按任意键恢复;询问是否休眠,并要求休眠时彻底关闭背光。

## 代码路径(正常休眠)

- Notification 服务 `display_off_delay_ms = 30000` → `sequence_display_backlight_off`
  → `notification_reset_notification_display_layer()` →
  `furi_hal_display_set_backlight(0)` → `furi_hal_light_set(LightBacklight, 0)` +
  `furi_hal_display_sleep()`(原实现 `DISPOFF 0x28` + `SLPIN 0x10`)。
- 临时加日志的验证固件串口输出(设备 uptime ~32.7 s,主机 29.88 s):

```text
I (31700) FuriHalDisplay: commit: avg=57ms max=110ms over 60 frames
I (32659) FuriHalDisplay: set_backlight(0) asleep=0
I (32659) FuriHalLight: LightBacklight=0 duty=0 e=0/0
I (32705) FuriHalDisplay: display_sleep: dispoff=0 slpin=0
```

即 GPIO7 的 LEDC duty 已置 0、面板命令返回 ESP_OK;RPC 截屏流确认 GUI 逻辑帧仍是
正常的桌面海豚待机动画(1024 B 有效帧),不是 GUI 画出白屏。

## 硬件根因:背光无法被 GPIO7 完全关断

对照上游 `cifertech/ESP32-DIV` 仓库 `Schematic/v2/Main-Schematic.jpg`:

- LCD 背光阳极 LEDA(pin 10)直接接 `3v3`(与 VDD 同网)。
- 阴极 LEDK1..4 连在一起,一路到 **Q4(SI2302 N-MOS)** 漏极(Q4 源极 GND,栅极
  IO7,带 R35 10k 下拉);另一路经 **R34(10R)** 直接到 GND。
- 因此 IO7 PWM duty=0 只关断 Q4,LEDK 仍经 R34→GND 有剩余电流,背光只是变暗而非
  熄灭。面板收到 `DISPOFF`/`SLPIN` 后像素进入 blanking(该常白屏在残余背光下呈
  白色),于是看到"全白屏幕"。按 (3.3V − Vf) / 10 Ω 估算仍有数十 mA 量级。

## 修正:休眠时画黑帧,不进入 DISPOFF/SLPIN

`components/furi_hal/furi_hal_display.c`(patch 内):

- `furi_hal_display_sleep()`:先置 `panel_is_asleep = true`;用私有 640 B DMA 行缓冲
  (不碰 GUI 可能仍在填充的 `rgb565_buf`)将整屏 GRAM 清为 `0x0000`;每行独立获取
  SPI 总线锁(失败重试 10 次),避免长时间占用总线;不再发送 `DISPOFF`/`SLPIN`;
  失效 `margin_painted` / `fb_shadow_valid` 缓存并发布 idle 状态。面板继续正常扫描
  黑色 GRAM,挡住残余背光 → 屏幕变黑。
- `furi_hal_display_wakeup()`:仅清除 `panel_is_asleep`、失效帧/边距缓存并清除 idle
  状态;下一次 GUI commit 重绘完整画面(XPT2046/键盘唤醒路径不变)。
- `furi_hal_display_commit()`、`display_paint_rect_unlocked()`、
  `furi_hal_display_draw_rgb565()`:休眠期间丢弃绘制;在获得总线锁后再检查一次
  `panel_is_asleep`,避免与休眠黑帧竞态(防止 UI 条纹盖在黑屏上)。
- 仍保留 `furi_hal_light_set(LightBacklight, 0)`(关断 Q4,把残余背光降到最低)。

## Build / Device / Host

- ESP-IDF v5.4.1 构建通过:`furi_esp32.bin` **2,611,904 B(0x27DAC0,41.95% /
  0x5F0000 槽)**,sha256
  `c9d6a1bdbc9b2eb9671407f5bbb062ac58bdd3d9aabb25da9ea4fe041ba0d7b1`
  (`~/DSH/Dev/div-flipper-artifacts/SHA256SUMS` 已更新;bootloader/分区表/
  otadata/sdcard 未变)。
- 烧录:`esptool write_flash 0x10000 furi_esp32.bin` 经 `/dev/ttyUSB0` 校验通过;
  启动日志 `Display initialized (128x64, scaled 312x156, stripe=8 lines, buf=5120
  bytes)`,随后 30 s 空闲转换无 `SPI bus busy` / flush 超时 / assert / panic。
- Host:`firmware-flipper/tests` **16 tests OK**。
- 工具:`div_rpc.py` 增加 `--serial <USJ 序列/MAC 子串>`(或环境变量
  `DIV_RPC_SERIAL`):本机同时枚举两个 `303a:1001` 设备
  (`80:45:6B:43:C1:E4` 为 DIV,`50:78:7D:62:1B:58` 为另一块板),避免复位/触发错板;
  composite qFlipper CDC 仍自动识别。

## Unverified

- **实物确认**:空闲 30 s 后屏幕应变为黑色/暗黑(不再全白);按任意 PCF 键后恢复
  原菜单/桌面画面(无残留黑屏/条纹)。串口日志与代码路径已验证,**目视结果尚未由
  用户确认**,不写成"已上机通过"。
- 该修正依赖"面板正常显示模式下 GRAM=0 为黑"这一已长期工作的显示行为;若某批次
  面板的 blanking/常白极性不同,仍需实物复核。
- 背光残余亮度由 R34 硬件决定(固件无法进一步关断);彻底断电需改板/拆 R34。
