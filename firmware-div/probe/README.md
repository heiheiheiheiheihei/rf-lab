# R1 探针(ESP32-DIV V2.0)

仅用于 R1 硬件体检,**不是产品固件**,不并入 `env:div`,不碰 `src/`。
串口走 CP2102(`/dev/ttyUSB0`,115200)。

## 构建

```bash
export PATH="$HOME/.platformio/penv/bin:$PATH"
cd firmware-div/probe
pio run -e probe
```

## 烧写 / 恢复

设备实际分区是 8 MB 标准表(app0 `0x10000/3264K`),探针只写 app0 并擦 otadata,
不动 bootloader/分区表;换回原固件时写回整片 16 MB 备份。

```bash
# 烧探针
esptool.py -p /dev/ttyUSB0 -b 921600 write_flash 0x10000 \
  .pio/build/probe/firmware.bin
esptool.py -p /dev/ttyUSB0 -b 921600 erase_region 0xE000 0x2000

# 恢复原片(备份在仓库外)
esptool.py -p /dev/ttyUSB0 -b 921600 write_flash 0x0 \
  /home/myf/DSH/Dev/div-backups/div-v2-original-2026-12-05.bin
```

## 串口命令

```
id / i2c / pcf [sec] / pcftest / touch / sd / sdhot
cc1101 / cc1101rx [sec] / cc1101replay / cc1101rxreplay [sec]
nrf 1|2|3 / batt / ip5306 / irrx [sec] / irtx
led r g b / beep [ms] / wifi [ssid pass] / ble / heap
```

- `pcf` 会先扫 8/9、0/1、5/6、4/5、1/2、2/3、15/16、47/48,找到 0x20–0x27 后打印 raw。
- `touch` 用 TFT 提示五个位置,打印 raw x/y/z 范围。
- `ble` 广播 `DIV-R1`,PIN=1234,5 次错 PIN 断开;需要手机 nRF Connect。
- `cc1101rx` 用 CC1101 OOK 异步模式在 GDO0(GPIO6) 抓边沿;`cc1101replay` 原样回放;
  `cc1101rxreplay` 抓完立即回放(C3 互测用)。
- `cc1101` 是带 20 ms 超时的裸 SPI,**不要**换回 SmartRC 的 `SpiReadStatus`
  (它用 `while(digitalRead(MISO))` 死等,无模块/无响应会把固件挂死)。

## 2026-12-05 实测注意

- 设备原固件是 **v1.9.1 SilentFOX**,不是 cifertech v1.7.2;整片备份 sha256
  `224577fac7a178fa284362dc18ff11e27999f601a450e12b107b63015fe17098`。
- I²C 8/9:**0x20 PCF8574** + **0x75 IP5306**;没有 0x55。
- 电池走 IP5306,GPIO2 不是电池 ADC(上游 V2 `BATTERY_ADC_PIN=-1`)。
- NRF #2/#3 正常,**#1(CE15/CSN4)未响应**。
- PCF 自检通过,但按键监视恒 `0xFF`;待确认 touch-only。

证据见 [`../../docs/evidence/2026-12-05-div-v2-bringup.md`](../../docs/evidence/2026-12-05-div-v2-bringup.md) §3.1。
