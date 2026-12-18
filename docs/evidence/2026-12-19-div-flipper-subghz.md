# DIV 0.8.0-div.50:Flipper Sub-GHz 协议复用 + `ir.saved` 桥接(2026-12-19)

前置/参考:[`../07-ref-flipper.md`](../07-ref-flipper.md) ·
[`../05-ref-esp32div.md`](../05-ref-esp32div.md) · 计划 [`../02-plan.md`](../02-plan.md) §5.9.2 B9 ·
许可 [`../../firmware-div/THIRD_PARTY_NOTICES.md`](../../firmware-div/THIRD_PARTY_NOTICES.md)

目标:**停止自研 Sub-GHz 协议轮子**——DIV 直接引入 Flipper Zero `lib/subghz` 的
33 个静态 OOK 协议与 `.sub` 处理;同时把 `ir.saved` 从 LEGACY 桥进服务层,兼容
vendored 上游 ESP32-DIV 的 IRR1 保存格式。

## Build

```bash
cd /home/myf/DSH/Dev/rf-lab-div
~/.platformio/penv/bin/pio run -d firmware-div -e div
python3 firmware-div/scripts/check_size.py
```

- 代码提交:`17e6084`(`div.50`;前置 `4da48a2`、`7ba8b3e`),工作区干净。
- RAM **193,520 / 327,680 = 59.1%**(引入前 58.0% / 190,120 B,对照为 div.49 基线)。
- Flash **1,985,065 / 3,342,336 = 59.4%**(引入前 57.0% / 1,905,309 B;+79,756 B 含
  33 协议 + 兼容层 + `ir.saved` 服务)。
- app 镜像 **1,985,424 B / 3,342,336 B = 59.4%**;`check_size.py` 上限 70% OK。
- `firmware.bin` sha256:
  `cd5250e843570cc356c4baae15f2c7ee3fa3462698be8bc864dea2069ce81171`。
- 分区表:`OK: DIV 8 MB table, app slots 0x330000, data end 0x800000`。

## Host

```bash
./firmware-div/tools/div_host_test.sh
```

```text
OK: 49 tools, cats={'wifi': 11, 'ble': 9, 'nrf': 6, 'subghz': 5, 'ir': 3, 'rfid': 8, 'gps': 2, 'sys': 5},
    danger={0: 21, 2: 16, 1: 12}, legacy=36, desc=19418 B
OK: div_tools.h up to date (49 tools)
OK: core C++ 0 failure(s)
bench capture  -> 0x555502
OK: EV1527 decoder (bench frame + synth round-trip)
OK: Flipper Sub-GHz wrapper (33 protocols, key/raw sub, encode/decode)
OK: envelopes sane (hello/tools/state/caps/events/ack)
OK: DIV host tests passed
```

新增 `test/host/div_flipper_test.c`(ASan/UBSan)覆盖:33 条注册表、`.sub` Key 往返
(`Protocol: Princeton`/`Key: 00 00 00 00 00 55 55 03`/`TE: 390`)、`.sub` RAW
(多行 `RAW_Data`、有符号 µs、`0` 终止)、EV1527 时序(H380 L9800 + 24 对)→ Flipper
Princeton 解码、encoder 重编码逐边沿一致、未知协议/空 RAW 拒绝。测试过程中复现了
上游 Flipper encoder 的 `encoder.front` 未初始化越界读,已在 33 个 vendored alloc 中修复。

## Device(免射频;未发任何 RF)

- 固件:`fw=0.8.0-div.50 build=17e6084`;端口 `/dev/ttyUSB0`(CP2102,DIV V2)。
- 烧录:`python3 firmware-div/tools/div_serial_ota.py --port /dev/ttyUSB0 --bin ... --baud 921600 --chunk 4096`
  → `[ota] verify ok slot=app0`,重启后 `fw=0.8.0-div.50`。
  (输出中的 `direct-read verify` 警告是既有设备特性,走 mmap verify 通过。)
- 串口命令(未动射频,`SUBGHZ CODE`/`SUBLOAD` 只写 RAM/SD):

```text
$ SUBGHZ PROBE
[sg] probe miso=1 ver=0x14 partnum=0x00 marcstate=0x01 rssi_raw=-43 rssi_dbm=-95.5 job=0 edges=0

$ SUBGHZ CODE 555503
[sg] code=555503 edges=50

$ SUBGHZ FSUB t_div50_final.sub
[sg] fsub /subghz/t_div50_final.sub: ok

$ SUBGHZ SUBLOAD t_div50_final.sub
[sg] subload t_div50_final.sub: edges=50 freq=433.920 proto=Princeton key=0000000000555503 bits=24

$ SUBGHZ DECODE 3
[sg] decode ok=1 proto=Princeton key=0000000000555503 bits=24 matches=1 edges=50 x3
```

- `ir.saved` 串口 JSON(未发 IR):

```text
$ div_console.py cmd ir.saved list --wait 5
{"t":"ack",... "tool":"ir.saved","action":"list","accepted":1,...}
{"t":"event",...,"kind":"done","cseq":1,...,"ms":9,"line":"OK /ir empty (no dir)","data":{"count":0}}

$ div_console.py cmd ir.saved send --param profile=missing.bin --arm --confirm send --wait 3
{"t":"ack",... "accepted":1,...}
{"t":"event",...,"kind":"err","cseq":1,...,"code":15,"line":"io","data":{"sent":0}}

$ div_console.py cmd ir.saved send --arm --confirm send --wait 2
{"t":"ack",... "ok":0,"code":5,"why":"param:profile"}
```

- `subghz.saved list`(SD):

```text
$ div_console.py cmd subghz.saved list --wait 20
{"t":"event",...,"kind":"done","cseq":1,...,"ms":14880,"line":"OK /subghz files=32","data":{"count":32}}
```

  说明:`/subghz` 现有 >32 个文件(历史 capture),`SdRow` 上限 32,所以该命令现在仍会扫描
  整个目录(≈14.9 s,原 `sdio::list` 行为)并在 32 行截断;本次只验证了 `.sub` 文件存在时
  列表不再报错,未单独证明新 `.sub` 位于前 32 行。

## Unverified

- **空口闭环未复测**:本次未发任何 Sub-GHz 或 IR 信号;Flipper 协议解码/回放只做了
  host 与免射频设备路径,真实 433.92/315 MHz 抓帧→回放需操作者在场另测。
- **`ir.saved` 真正发送**:`/ir` 目前为空;DIVIR1 与上游 IRR1 两种文件的发送代码已接,
  但未用真实 IR 文件或电器验证(`sendRaw` 路径尤其未上机)。
- **`.sub` 文件在 `subghz.saved` 表格中的可见性**:未验证(受 32 行上限影响)。
- **C3 主线未变**:`master` 仍是清洁室策略,未引入本目录;只在 `hw/esp32div` 分支落地。
