# 2026-12-13 第二块 C3:刷写与自检

状态:`measured` · 固件 `0.7.2` build `68b2bf5`(HEAD)· 设备 MAC `AC:EB:E6:4B:AB:E8`

## 结论

**刷写与启动正常,只读自检 26/26;但这块板子没有接 YS-RF34DL 模块,
所以 RF 动作 0/3 全部拿不到 ACK。** 模块的 RX 脚在悬空时会被持续读成噪声:
`rx_bytes` 每秒约 +100,`resync` 一路涨,`frames` 始终 0 —— 这就是"模块没接"的指纹。

## 设备识别

| 项 | 值 |
|---|---|
| 端口 | `/dev/ttyACM1`(`usb-Espressif_USB_JTAG_serial_debug_unit_AC:EB:E6:4B:AB:E8-if00`) |
| 芯片 | ESP32-C3 QFN32 r0.4,4 MB(XMC),40 MHz,USB-Serial/JTAG |
| 原固件 | Arduino "Hello from USB CDC!" 测试 sketch(没有 RF-Lab 固件) |
| 原镜像备份 | `/home/myf/DSH/Dev/div-backups/c3-new-acebe64babe8-2026-12-13.bin`(4 MiB)sha256 `186e2b567ad6588d5c15606e0bcd51951494f0ead97555b6b02a9cf929d62b2c` |
| 烧录 | `./tools/flash.sh /dev/ttyACM1`:bootloader 0x0 + 分区表 0x8000 + app 0x20000(1,128,400 B)+ 擦 otadata;每段 `Hash of data verified` |

## 刷写后

```
# RF-Lab fw=0.7.2 (ESP32-C3 + YS-RF34DL)
# build=68b2bf5 ui=d0824ba5
# module UART1 9600 8N1 TX=GPIO3 RX=GPIO4
# oled 72x40 @0x3C present=yes on=yes flush=57 err=0
# net mode=ap ap_on=1 has_creds=0 ap=RF-Lab-ABE9 ap_ip=192.168.4.1
# ble on=on adv=yes conn=no name=RF-Lab-ABE9 pin=set
# codebook ver=2 count=0/64
# heap free=42076 min=41892
```

| 自检 | 结果 |
|---|---|
| `tools/device_selftest.py --port /dev/ttyACM1`(只读) | **26/26 通过**,1 skip(`no --tx`) |
| `--tx --tx-repeat 3` | **0/3**:`SEND`/`LONG`/`STOP` 均无 `F0/FE/FF` |
| 模块 UART 指纹 | `rx_bytes=4501 frames=0 acks=19 stray=188 resync=4287`,且每秒持续增长 |

## 未验证 / 下一步

- 未接模块:**没有空口、没有收发**。接上 YS-RF34DL(3V3、GND、GPIO3→RXD、GPIO4→TXD)后重跑
  `--tx`,再过 `RSSI/` 收码,才算 RF 可用。
- 这块板子适合当**第二接收机/发送机**:接上模块后可做 C3↔C3、C3↔DIV 双向对照。
- 原镜像恢复路径:`esptool write_flash 0x0 c3-new-acebe64babe8-2026-12-13.bin`(4 MiB 整片)。
