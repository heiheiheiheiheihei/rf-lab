# 2026-12-19 · Flipper 移植:横屏(天线左)+ 按键方向实物确认

关联:[`2026-12-19-flipper-landscape-left.md`](2026-12-19-flipper-landscape-left.md)

状态:**`measured`(用户现场确认)**

- 固件:`furi_esp32.bin` 2,611,952 B,sha256
  `114f9cefea33ad61ff3a195a96fb37acdf9ac8c3de644533e474b00916d5d778`
  (ESP32-DIV V2,ILCD 横屏 320×240、MADCTL `MV|MX|MY|BGR` = `0xE8`、UI 312×156 居中;
  `BOARD_INPUT_DPAD_ROTATE=1`:bit7→Left、bit5→Right、bit3→Down、bit4→Up)。
- 用户确认(聊天原话):「屏幕和按键都没有问题」。
- 含义:横持(天线在左、D-pad 在右)时屏幕方向/镜像/颜色正确;PCF8574 四方向与
  SELECT 按键方向与 UI 一致。此前竖屏中间版与横屏配置的旋转/镜像/橙蓝反色问题关闭。
- 仍未单独确认:长按 SELECT=Back 手感、XPT2046 触摸手势方向/阈值、蜂鸣器/WS2812、
  空口射频、30 min soak。
