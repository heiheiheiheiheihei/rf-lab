# 2026-12-19 · Flipper 移植:横屏(天线在左)+ 按键方向重映射

关联:[`../09-ref-flipper-port.md`](../09-ref-flipper-port.md) ·
[`../../firmware-flipper/README.md`](../../firmware-flipper/README.md) ·
[`2026-12-19-flipper-display-fix.md`](2026-12-19-flipper-display-fix.md)(上一版竖屏修正)

状态:**Build PASS** · **Host PASS(16 tests)** · **Device PARTIAL**
(RPC 冒烟/启动日志通过;实物屏幕与 PCF 方向需用户现场确认)

## 需求

用户要求:**天线在左侧、屏幕水平(横屏)、按键方向同步调整**。
即相对 stock 竖持姿态(天线在上)把设备逆时针转 90°,D-pad 在屏幕右侧,
按 Flipper 横屏 UI 使用。

## 配置推导

- 已确认 stock 竖屏 = TFT_eSPI rotation 2 = `MY | BGR`(MADCTL `0x88`)。
- 在 stock 竖屏(设备坐标 P:X 右/Y 下)下,实测/推导当前 MADCTL 的映射;
  逆时针转 90° 后(天线朝左)需要的 UI 映射为:
  逻辑 +x(右)→ P +Y;逻辑 +y(下)→ P -X。
- 对应 TFT_eSPI **rotation 3** = `MV | MX | MY | BGR` = **MADCTL `0xE8`**,
  面板逻辑尺寸 320×240。
- 实际 MADCTL 组合:上一版横屏配置 `MV|MX`(0x60)缺 `MY` 且是 RGB → 旋转方向/镜像
  与 R/B 反色(照片里的蓝底);本版 `MV|MX|MY|BGR`(0xE8)在"天线左"姿态下正向不镜像。

| 项 | 上一版(竖屏) | 本版(横屏,天线左) |
|---|---|---|
| `BOARD_LCD_H_RES × V_RES` | 240 × 320 | **320 × 240** |
| `BOARD_LCD_SWAP_XY` | false | **true** |
| `BOARD_LCD_MIRROR_X` | false | **true** |
| `BOARD_LCD_MIRROR_Y` | true | **true** |
| `BOARD_LCD_COLOR_ORDER_BGR` | true | **true** |
| MADCTL | `0x88`(MY\|BGR) | **`0xE8`(MV\|MX\|MY\|BGR)** |

UI 缩放:Flipper 128×64 等比放大到 **312×156** 居中(320×240,4 px 侧边距,
上下留 42 px 边;DMA stripe 缓冲 5,120 B)。

## 按键方向重映射

PCF8574 物理位保持 stock 定义(已验证与 `firmware-div/src/shared.h` 一致):
`bit7` 朝天线臂、`bit5` 背天线臂、`bit3` 原左、`bit4` 原右、`bit6` SELECT。
设备逆时针 90°(天线在左)后,各物理臂在世界横屏中的指向:

| 物理位(PCF) | stock 名称 | 天线左姿态下指向 | 新 Flipper 逻辑键 |
|---|---|---|---|
| bit7 | UP(朝天线) | 屏幕左 | **InputKeyLeft** |
| bit5 | DOWN(背天线) | 屏幕右 | **InputKeyRight** |
| bit3 | LEFT(原左) | 屏幕下 | **InputKeyDown** |
| bit4 | RIGHT(原右) | 屏幕上 | **InputKeyUp** |
| bit6 | SELECT | — | InputKeyOk(长按仍映射 Back) |

实现:board 新增 `BOARD_INPUT_DPAD_ROTATE 1`;`target_input.c` 的 `keys[]` 按该宏
把物理 PcfKey 映射到旋转后的逻辑 `InputKey`(默认 0 仍为 stock 方向)。
PCF 初始化日志仍打印物理位:`UP=7 DOWN=5 LEFT=3 RIGHT=4 SELECT=6`。

XPT2046 触摸方向(未实机校准)同步按同一旋转改猜测值:
`BOARD_TOUCH_SWAP_XY=1, INVERT_X=0, INVERT_Y=1`(raw x/y → 横屏 UI 方向)。

## Build / Device

- ESP-IDF v5.4.1;`furi_esp32.bin` **2,611,952 B(0x27DAF0,42.0% / 0x5F0000 槽)**,
  sha256 `114f9cefea33ad61ff3a195a96fb37acdf9ac8c3de644533e474b00916d5d778`
  (`~/DSH/Dev/div-flipper-artifacts/SHA256SUMS` 已更新)。
- 启动日志:`Display initialized (128x64, scaled 312x156, stripe=8 lines, buf=5120 bytes)`;
  `PCF8574 @0x20 initialized (UP=7 DOWN=5 LEFT=3 RIGHT=4 SELECT=6)`;
  `BT disabled in settings`;`SdUpload listening ... free=126,984 largest=57,344`。
- RPC 冒烟(关串口后恢复 USJ):`ping` OK、`lock=False`;截屏流 desktop/menu/
  Sub-GHz/Read 4 帧各 1,024 B orient=0;`tap OK → 菜单`、`app_start subghz → 0`、
  BACK 回桌面;日志 **0** assert/Guru/Backtrace/panic。
- Host:`firmware-flipper/tests` 16 tests OK。

## Unverified

- **实物目视**:横持(天线在左、D-pad 在右)时屏幕是否正向、橙色底/黑像素、
  无左右/上下镜像;PCF 四方向与屏幕上下左右是否一致(尤其 UP/DOWN/LEFT/RIGHT 旋转)。
- XPT2046 手势方向/阈值(仅按旋转关系改猜测值);长按 SELECT=Back 手感;
  蜂鸣器/WS2812;空口射频;30 min soak。
