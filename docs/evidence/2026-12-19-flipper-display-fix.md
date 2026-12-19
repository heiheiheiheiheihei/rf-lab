# 2026-12-19 · Flipper 移植:ILI9341 方向/镜像/色序修正(M2 上机反馈)

关联:[`../09-ref-flipper-port.md`](../09-ref-flipper-port.md) ·
[`../../firmware-flipper/README.md`](../../firmware-flipper/README.md) ·
[`2026-12-19-flipper-port-m2-usb-rpc.md`](2026-12-19-flipper-port-m2-usb-rpc.md)

状态:**Build PASS** · **Host PASS(16 tests)** · **Device PARTIAL**
(RPC 冒烟/日志确认新配置生效且无 panic;实物屏幕目视与 PCF 方向需用户现场确认)

## 现象(用户照片 + 反馈,2026-12-19 19:3x)

- 设备竖持(天线在上、D-pad 在下、屏幕为 240×320 竖屏):
  **画面旋转 90° 且左右镜像**,D-pad 上下左右与屏幕方向不一致;
- 照片中整屏背景为亮蓝色、文字黑色(应为 Flipper 的橙色背景/黑色像素),
  即 R/B 通道也对调了。

## 根因

`board_esp32div.h` 之前按"横屏 320×240"配置:

| 项 | 修正前 | 修正后 |
|---|---|---|
| `BOARD_LCD_H_RES × V_RES` | 320 × 240 | **240 × 320**(竖屏原生) |
| `BOARD_LCD_SWAP_XY` | `true` | **`false`** |
| `BOARD_LCD_MIRROR_X` | `true` | **`false`** |
| `BOARD_LCD_MIRROR_Y` | `false` | **`true`** |
| `BOARD_LCD_COLOR_ORDER_BGR` | `false`(RGB) | **`true`**(BGR) |
| 最终 MADCTL | MV \| MX = `0x60` | **MY \| BGR = `0x88`** |

- 对照本仓库 `firmware-div`(已验证过的 stock DIV V2 固件):`shared.h` 对 V2 设
  `TFT_ROTATION 2`;TFT_eSPI `ILI9341_Rotation.h` 的 rotation 2 =
  `MY | TFT_MAD_COLOR_ORDER`,且默认 `TFT_MAD_COLOR_ORDER = TFT_MAD_BGR (0x08)`,
  `_width=240,_height=320` 竖屏。之前配置少了 90° 旋转差异并多了一个轴镜像,
  正好对应"上下左右与按键方向不符 + 左右镜像"。
- 颜色:面板为 BGR 顺序;之前 RGB 使 `0xA0FD`(字节交换后的橙色 0xFDA0)
  R/B 对调显示成蓝色(与 `furi_hal_display.c` 注释里“Flipper orange shows up as blue”一致)。
- 按键映射无需改:`target_input.c` 的 PCF 位映射(UP=7, DOWN=5, LEFT=3, RIGHT=4,
  SELECT=6)与 stock `firmware-div/src/shared.h` 的 `BTN_*` 完全一致;显示改为 stock
  竖屏朝向后,物理方向与 UI 方向一致。

## Build

- ESP-IDF v5.4.1;`furi_esp32.bin` **2,611,952 B(0x27DAF0,42.0% / 0x5F0000 槽)**,
  sha256 `a9a45b039fc8c2c579e0fd5f15f6cd86b833b5dc328f8cc5b2e538fab3832e18`
  (`~/DSH/Dev/div-flipper-artifacts/SHA256SUMS` 已更新)。
- 仅改 `board_esp32div.h` 显示配置;其余同 M2 最终构建(动画帧预算、BLE 默认关、
  截屏流 OOM 防护等)。
- 启动日志:
  `FuriHalDisplay: Display initialized (128x64, scaled 232x116, stripe=8 lines, buf=3840 bytes)`。
  竖屏 240×320 下 UI 等比缩放到 **232×116 居中**(上下留橙/黑边;Flipper UI 是
  128×64 横屏,竖屏只能 letterbox);DMA stripe 缓冲从 5,120 B 降到 3,840 B,
  启动 `SdUpload` 空闲 heap **128,256 B / maxcount 59,392 B**。

## Host / Device

- Host:同 M2,`firmware-flipper/tests` **16 tests OK**。
- Device(串口 `ttyUSB0` + 原生 USB RPC `div_rpc.py` 冒烟,最终镜像 `a9a45b03`):
  - `ping` OK、`lock=False`;截屏流 4 帧(desktop / 菜单 / Sub-GHz 菜单 / Read)均 1,024 B、
    orient=0;`tap OK → 菜单`、`BACK → 桌面`、`app_start subghz → 0`、
    Read 后两次 BACK 回桌面(`lock=False`)。
  - 关闭串口 3 s 后 `Composite uninstalled, USB-Serial-JTAG restored`;
    整段日志 **0 处** assert/Guru/Backtrace/panic。
  - 控制台 heap:会话关闭 `98,244`;bridge 停止 `121,504 / 47,104`。

## Unverified

- **实物屏幕目视**:需用户刷入 `a9a45b03` 后确认:竖持时画面是否正向、左右不镜像、
  橙色背景/黑像素、D-pad 上下左右与 UI 一致。RPC framebuffer 不经过 MADCTL,
  无法从主机侧验证物理方向/颜色。
- XPT2046 触摸手势方向/阈值(现在与竖屏绑定,`BOARD_TOUCH_*` 仍待实机校准);
  PCF 五键长按 SELECT=Back 手感;蜂鸣器/WS2812;空口射频;30 min soak。
