# 2026-12-19 · Flipper 移植:休眠黑帧修正实物确认

关联:[`2026-12-19-flipper-display-sleep.md`](2026-12-19-flipper-display-sleep.md) ·
[`../09-ref-flipper-port.md`](../09-ref-flipper-port.md)

状态:**实物确认 PASS**(用户现场确认)

## 确认内容

烧录休眠黑帧修正固件(sha256 `c9d6a1bdbc9b2eb9671407f5bbb062ac58bdd3d9aabb25da9ea4fe041ba0d7b1`,
2,611,904 B)后,设备 30 s 空闲进入休眠:

- 屏幕为黑色/暗黑,**不再出现全白屏**;
- 按 PCF 键唤醒后恢复原桌面/菜单画面,**无黑屏残留或条纹**。

用户现场回复:**"没问题"**。

## 结论与边界

- 证实 ESP32-DIV V2 背光 `LEDK` 经 R34(10R)旁路导致 GPIO7 PWM 无法完全关断的判断;
  "休眠清黑 GRAM + 暂停 commit/draw + 唤醒重绘"的软件修正有效。
- 残余背光由 R34 硬件决定,软件无法彻底断电;若要物理断电需改板(拆 R34)。
- 其余未验项不变:长按 SELECT=Back 手感、XPT2046 触摸方向/阈值、蜂鸣器/WS2812、
  CC1101/IR/NRF24 空口、BLE WiFi 主机、30 min soak。
