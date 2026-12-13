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

## 电学指纹:模块没有驱动 RX(2026-12-13 15:3x 复测)

接线"检查过"之后重测,**结论没变,但证据更硬**:第二块 C3 的模块 RX(GPIO4)是**悬空**的,
不是模块在发数据。

| 观测 | 数值 | 判读 |
|---|---|---|
| 9600 空闲 10 s 的 RX 字节 | 940 B / **101 个突发** | 不是 UART 帧流 |
| 突发周期 | **~110 ms**(0.110/0.210/0.310…)| 与 AP beacon(102.4 ms)同步 |
| 每突发形态 | 9 字节,含 `14 00 20 04 1E` / `00 04 A0 10 3C` | 射频耦合到高阻输入,不是模块协议 |
| `RECOVER`(9600/4800/57600/115200) | 全部 `ERR RECOVER failed` | 四个波特率都无 `F1` |
| `MON TX` | `FD 02 F1 00 00 00 00 DF` 正常写出 | C3→模块方向的字节确实在发 |
| 同固件同命令对照(ttyACM0 旧 C3) | `ACK 0xF0` 779 ms | 固件/命令/方法都没问题 |

**判读:模块侧没有在驱动 TXD。** 三种可能等价:模块没供电、模块 TXD 没接到 GPIO4(接到别的脚)、
或模块损坏。悬空脚 + Wi-Fi 信标耦合会稳定出现"每 ~110 ms 一簇 9 字节"的假数据,
这正是"模块没接/没电"的指纹——**不要把这些字节当成模块协议解析**。

### 下一步(二分定位)

1. 短接 GPIO3↔GPIO4(模块先拔掉)→ `RAW FD F4 03 55 55 03 4B DF` + `MON ON`,
   应看到自己发的 8 字节回显:证明 C3 的 TX/RX 都通;
2. 把这颗模块接到**已知好**的旧 C3(`/dev/ttyACM0`)上:`SEND 1` 应回 `ACK 0xF0`。
   回 → 模块好、问题在第二块板的接线/供电;不回 → 模块坏或没电;
3. 量模块 VCC 对 GND 的 3.3 V 与模块指示灯。
