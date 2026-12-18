# 调试效率手册(DIV / C3 台架)

本文件是"怎么调试"的唯一出处。原则只有一条:**任何需要人眼、人耳或人手参与的
调试步骤,只要能用一行命令或一条串口通道替代,就必须替代。**
凡是本文列出的"低效法"都是真实浪费过时间的做法(2026-12-13 之前)。

## 一、对照表(低效 → 高效)

| # | 低效做法(踩过) | 代价 | 现在改成 | 落地 |
|---|---|---|---|---|
| 1 | 用 `UI SNAP`(240×320 RLE)**截图**看 STATE/PULSES/RSSI,再靠眼睛读数字 | 每次试验 20–30 s,数据还不能进脚本 | `SERIAL JSON`:一行命令进、ack/event JSON 出,字段全结构化 | `div_debug.cpp` + `tools/div_console.py`(div.18) |
| 2 | 固件验证**拉手机在环**:`adb` + WebView CDP 注入 DOM、模拟点击 PIN 鉴权 | ColorOS 杀后台、devtools socket 断、Activity 重建都会打断;10 分钟 soak 被人划掉一次就白跑 | 固件行为一律走串口 JSON;**手机只用于客户端 UX 验收** | `div_ble_check.py`(UX/长连)+ `div_console.py`(固件) |
| 3 | CC1101 挂了只能"猜":拔插 USB、等结果 | 一轮 1–2 分钟,还判断不出是模块还是固件 | `SUBGHZ PROBE` 一条命令:VERSION/PARTNUM/MARCSTATE/RSSI/MISO | div.19 |
| 4 | 锁死只能**整机断电**(人手操作) | 每次要人配合 | `SUBGHZ KICK`(80 时钟踢 SPI)+ bring-up 自动重试 2 次 | div.18/19 |
| 5 | 报错后没有下一步:错误行只说 "miso timeout" | 不知道该复位还是该断电 | 恢复阶梯写进错误文案:`KICK` → `SERIAL` 复位 → 断电 | div.17/19 |
| 6 | 烧录前反复踩门:`--backup` 必填、`.sha256` sidecar 缺失、分区表白跑 | 3 次失败才写进 flash | `div_flash.py --backup` 缺省**自动挑**最新带 sidecar 的 16 MiB 备份(门禁不变) | div.19 |
| 7 | 改一行就 `pio run` + 烧一次,一轮 2–4 分钟 | 一晚上烧十几次 | 攒一批改动 → **tag 前只 build 一次**;版本号 `DIV_VERSION` **最后**才 bump(否则 `build=…+dirty` 指纹不干净) | 见 §三 |
| 8 | soak 绑手机(10 min) | 一次 10 分钟且不可自动 | `div_console.py soak --cycles N`:capture/stop 循环 + heap 采样,输出 `fails / pulses min-med-max / heap delta` | div.19 |
| 9 | 等 CI 用 `sleep 20` 轮询 | 白等,还打断节奏 | `gh run watch <id> --exit-status` 一次等到底 | 见 §三 |
| 10 | 证据数字靠人从终端**手抄**进 markdown | 抄错/漏抄,还得回头核 | `div_console.py script <场景文件>` 直接打印 markdown 表格行 | div.19 |
| 11 | 两个句柄同时开 `/dev/ttyUSB0` | 读流互相吞字节,现象诡异 | **单句柄**规则:一个脚本一个 `Console`,不要并行 open 同口 | `div_console.py` |
| 12 | 靠 `grep shared.h` 猜引脚,并在分支里迷路 | 十几分钟查"某板某脚" | 先看 `hardware/wiring.json`(唯一源)+ 生成头 `wiring_config.h`;DIV 侧用 `SUBGHZ PROBE` 验真 | §二 |
| 13 | 用截图证明"CAPS OK / 工具在不在" | 只能看到屏幕写了什么 | `hello`/`tools` 的 JSON(串口或 BLE) | div.18 |
| 14 | **异常慢只忍着/换更快的参数绕过**,不查为什么慢 | 串口 OTA 推 1.9 MB 要 13.5 分钟;实际是主机 `serial.Serial(timeout=0.2)` + `read(4096)` 每块都等满 0.2 s。改 timeout=0.02 后 261→81 ms/块,460800 下 38 ms/块,窗口 2 实测 27.6 ms/块;再把块加到 4 KB + 921600,1.9 MB 推到 65 s | **"慢"本身就是缺陷**:先量单步耗时(命令 RTT、每块耗时、单次 build/flash 时长)定位瓶颈再解决;不要靠"忍"或"换参数"收场 | div.39/47,提交 `5169087`/`ca31771`/`f050faa` |

## 二、默认调试路线(按顺序,不跳步)

```
现象出在固件?
├─ 先 SUBGHZ PROBE / BLE INFO / SERIAL JSON 的 hello  → 一条命令定性
├─ 无线电相关:PROBE 不通 → SUBGHZ KICK → 再不通 → DTR 复位 → 再不通 → 才断电
├─ 行为不符:用 SERIAL JSON 发同一份 CmdIn,看 ack/event 的 code 与 data
│    (ack 有 code;done 的 data 有 pulses/rssi/frames/decoded/saved)
└─ 只有"客户端体验"类问题(布局、PIN 卡、断线重连)才上手机 + div_ble_check.py
```

**不要再做的事**:用截图读数字、把手机放在固件验证链路里、靠人拔插做
常规复位、靠手抄数字写证据。

## 三、命令速查

```bash
# 一眼看无线电是否活着(ver 应为 0x14 / partnum 0x00)
python3 firmware-div/tools/div_console.py --port /dev/ttyUSB0 probe
# 测某个发射机的频点:关掉 43 kHz 滤波器前的平台,逐点读 RSSI
#   SUBGHZ RSSI 433.920  ->  [sg] rssi mhz=433.920 raw=59 dbm=-44.5
#   配合 C3 的 LONG <id>(连续发),扫 433.86..434.06 / 步进 10 kHz,
#   再用"回放能否被 C3 解出"做功能确认(比 RSSI 平台更准)
# 锁死自救(不动电源)
python3 firmware-div/tools/div_console.py --port /dev/ttyUSB0 kick
# 发一条命令,拿 ack + event JSON
python3 firmware-div/tools/div_console.py --port /dev/ttyUSB0 cmd subghz.replay capture \
    --param freq=433.92 --wait 1.2
# soak:堆/失败率/脉冲统计
python3 firmware-div/tools/div_console.py --port /dev/ttyUSB0 soak --cycles 20
# 场景脚本 -> markdown 证据表格
python3 firmware-div/tools/div_console.py --port /dev/ttyUSB0 script bench/scn-capture.txt
# 串口 OTA(写非当前 OTA 槽 + SHA-256 + 切槽重启;日常改固件用这条,不接 esptool)
python3 firmware-div/tools/div_serial_ota.py --port /dev/ttyUSB0 \
    --bin firmware-div/.pio/build/div/firmware.bin --baud 460800
# 烧录(备份自动挑,门禁不变;救砖/恢复原厂走这条)
python3 firmware-div/scripts/div_flash.py flash-app --port /dev/ttyUSB0 \
    --bin firmware-div/.pio/build/div/firmware.bin

# Flipper 协议解码 / .sub(div.50):
#   SUBGHZ DECODE [n]          用当前 RAM 边沿跑 Flipper 33 协议;n=重复次数(单帧常见 needs 3)
#   SUBGHZ FSUB <name.sub>     把当前解码(或 EV1527 码)写成 Flipper .sub Key 到 /subghz
#   SUBGHZ SUBLOAD <name.sub>  读 /subghz 的 .sub(Key/RAW)进 RAM,不发 RF
# 运行时射频 profile(不用重烧:频率/调制/速率/带宽/同步字/AGC/PA)
#   SUBGHZ PROFILE                          -> 打印当前 profile
#   SUBGHZ PROFILE freq=434.775 mod=ook rate=4.8 bw=43 sync=D391 agc=1C pa=C0
#   SUBGHZ PROFILE reset                    -> 回到 R1 默认(OOK 115k/203kHz)
# 窄带 RSSI(第二个参数是带宽 kHz,不填=43)
#   SUBGHZ RSSI 434.775 43                  -> 窄带定位载波中心
# 等 CI 一次到底
gh run watch $(gh run list --branch hw/esp32div --limit 1 --json databaseId -q '.[0].databaseId') --exit-status
# 手机端(仅 UX):全量验收
cd firmware-div && python3 tools/div_ble_check.py --soak 15
```

## 四、边界

- 串口 JSON 通道的信任边界是**物理 USB 线**,和已有的 `UI TAP` 注入口同级;
  它不是加密,也不是远程门控。BLE 的 PIN 门不变。
- `SUBGHZ PROBE` 只读寄存器(不发 SRES),不会打断正在跑的任务;
  `SUBGHZ KICK` 会动 CS/时钟,只在没有任务时用。
- 手机验收(`div_ble_check.py`)仍然是"真机客户端"的唯一证据来源,
  串口通道不能替代它来证明 Android 端行为。
