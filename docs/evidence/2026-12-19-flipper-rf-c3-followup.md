# 2026-12-19 · Flipper 移植:Sub-GHz 与 C3 互测补测(GUI 回放 / 频率分析 / Read RAW)

关联:[`../09-ref-flipper-port.md`](../09-ref-flipper-port.md) ·
[`2026-12-19-flipper-rf-c3-mutual.md`](2026-12-19-flipper-rf-c3-mutual.md)(上一轮双向收发) ·
[`../../firmware-flipper/README.md`](../../firmware-flipper/README.md)

状态:**Device PASS**(GUI Saved 回放双频段、Frequency Analyzer 双频段、Read RAW
记录/保存/回放 315 均通);**RF Spectrum 在无 PSRAM 的 DIV 上实测无法启动**(报
`Unable to start RF Spectrum`,无崩溃);433.92 Read RAW、其它协议族、IR/NRF24、距离/soak 未测。

固件与上一轮相同:`furi_esp32.bin` 2,611,904 B / 0x27DAC0,sha256
`0ba446d6faf711d3ce31b82496903bdfbe4cefbdb6c02371598ea2b9e5c1d673`
(本次补测未改代码);对端 C3:`0.7.2` build `68b2bf5` + YS-RF34DL(`/dev/ttyACM1`)。

## 1. GUI Saved 菜单回放(Princeton `.sub` → C3)

在 DIV 上 `Sub-GHz → Saved` 选中 `rf_c3_*.sub`(文件浏览器见
[`saved-browser`](2026-12-19-flipper-rf-saved-browser.png))→ `Emulate` → 进入
Transmitter 信息页(如 [`gui-tx-433`](2026-12-19-flipper-rf-gui-tx-433.png) 显示
`Princeton 24bit 433.92 AM / Key:0x00555503 / Sn:0x05555 Btn:03 (8b) / Te:348us GT:Te*28`)
→ 按住 OK 2.0 s → 松开;C3 串口实时收到:

| DIV 文件 | 频段 | C3 接收串口 | 判定 |
|---|---|---|---|
| `rf_c3_433.sub` | 433.92 MHz | `RX id=1 band=433M code=5555034A` | ✅ |
| `rf_c3_315.sub` | 315.00 MHz | `RX id=21 band=315M code=5555034A` | ✅ |

说明上一轮发射走的是 RPC `Sub-GHz RPC` 场景(load file + button press),本轮补齐
**普通 GUI 文件浏览器 → Saved → Emulate → 按住 Send** 路径;两者都通。

## 2. Frequency Analyzer(双频段载波检测)

`Sub-GHz → Frequency Analyzer`,C3 用 `LONG <id>` 持续发(收到首帧 `0xFE` 后模块保持发射),
`STOP <id>` 停止:

| C3 持续发 | DIV 屏幕(发射中) | DIV 屏幕(停止后历史) | 判定 |
|---|---|---|---|
| `LONG 1`(433M 5555034B,`ACK 0xFE`,183 ms) | **433.948 MHz**,RSSI 柱高([截图](2026-12-19-flipper-rf-freq-analyzer-433.png)) | 历史 `433.889 MHz`([截图](2026-12-19-flipper-rf-freq-analyzer-433-after.png)) | ✅ |
| `LONG 21`(315M 5555034B,`ACK 0xFE`,185 ms) | **314.999 MHz / 315.019 MHz**,RSSI 柱高([截图](2026-12-19-flipper-rf-freq-analyzer-315.png)) | — | ✅ |

细扫步进 20 kHz + 模块/CC1101 频偏,读数落在 315.00/433.92 附近;停止后
`STOP 1` 回 `ACK 0xFF STOPPED`(50 ms),`STOP 21` 回 `0xFF`(41 ms)。

## 3. Read RAW 记录 / 保存 / 回放(315 MHz)

流程:`Sub-GHz → Read RAW`(315.00 AM650,stub 见
[`start`](2026-12-19-flipper-rf-readraw-315-start.png))→ OK 开始 REC → C3
`SEND 21`(`ACK 0xF0`,811 ms)→ DIV 屏幕波形与采样([`rec`](2026-12-19-flipper-rf-readraw-315-rec.png))→
OK 停止([`stopped`](2026-12-19-flipper-rf-readraw-315-stopped.png))→ RIGHT Save →
默认名 `RAW_oh_no_habar`([`savename`](2026-12-19-flipper-rf-readraw-315-savename.png))→
OK 保存成功并回到 Read RAW 载入态([`saved`](2026-12-19-flipper-rf-readraw-315-saved.png))。

- 通过 RPC 读取保存文件 `/ext/subghz/RAW_oh_no_habar.sub`:
  - **12,414 B**,`Frequency: 315000000`,`Preset: FuriHalSubGhzPresetOok650Async`,
    `Protocol: RAW`,**2,661 samples / 2,717 ms**;
  - 按 Princeton 脉冲宽度解码,文件内含 **12 帧**完整的 `0x555503` 24-bit 帧。
- 回放:`Sub-GHz → Saved → RAW_oh_no_habar.sub` 进入 Read RAW 载入态
  ([`replay`](2026-12-19-flipper-rf-readraw-315-replay.png))→ 按住 OK 6.0 s → C3 收到:
  - `RX id=21 band=315M code=5555034B` ×3(约 15.0 / 17.7 / 20.4 s)。
- 小坑:若残留旧 `RAW_*.sub`,默认随机名会撞名,Name signal 会弹
  "This name exists! Choose another one.";删掉旧文件或改名后再保存即可(非固件 bug)。

### 观察:C3 `LONG` 与 `SEND` 波形在 RAW 里的差异

- 用 C3 `SEND 21` 抓的 RAW:每帧 24 bit 为 `...00000011`(末 bit 1,末 low ≈0.35 ms),
  回放被 C3 正确解为 `5555034B`。
- 用 C3 `LONG 21` 持续发时抓的 RAW(10,382 samples / 9,768 ms):每个重复帧
  第 24 bit 的 low 脉宽测得约 **1.37 ms**(正常应 ≈0.35 ms),回放时 C3 解成
  `RX id=27 band=315M code=5555024B`(末 bit 变 0)。
- 结论:做固定码 RAW 抓取/回放对比时用 `SEND` 单帧;`LONG` 的连续波形末尾脉宽与
  单帧不同,回放结果会偏 1 bit(不是 DIV 解码/发射栈错误;上一轮 Princeton 协议
  Read 对 C3 `SEND` 解码为 `0x555503` 完全一致)。

## 4. RF Spectrum(无 PSRAM 板限制,Device FAIL/优雅报错)

`Sub-GHz → RF Spectrum` → OK:界面显示 **"Unable to start RF Spectrum."**
([截图](2026-12-19-flipper-rf-spectrum-nopsram.png)),随后回到 Sub-GHz 菜单;RPC ping
和后续按键正常,无 panic。DIV 控制台:

```text
E (10188) SubGhzSpectrum: Buffer alloc failed (fb=0 wf=0 stripe=0x3fcf26cc);
  PSRAM free/largest=0/0, DMA free/largest=18348/17408
```

原因:`applications/main/subghz/views/subghz_spectrum.c` 的 `subghz_spectrum_start()`
只从 `MALLOC_CAP_SPIRAM` 分配全屏 RGB565 `fb`(320×240×2 = 153,600 B)和 `wf`;
本板 `CONFIG_SPIRAM` 关闭、PSRAM 堆为 0,分配返回 NULL → 启动失败。属于本板无 PSRAM
限制(与全局 512 KB SRAM/无 PSRAM BOM 一致);当前表现是错误页而非崩溃。若要在本板提供
RF Spectrum,需要改成内部 RAM 行缓冲/低分辨率渲染,或隐藏该菜单项。

## 证据文件

- 日志:[`2026-12-19-flipper-rf-c3-followup.log`](2026-12-19-flipper-rf-c3-followup.log)
- 截图:`gui-tx-433/315.png`、`saved-browser.png`、`freq-analyzer-433/315.png`、
  `freq-analyzer-433-after.png`、`readraw-315-start/rec/stopped/savename/saved/replay.png`、
  `spectrum-nopsram.png`(均在本目录,前缀 `2026-12-19-flipper-rf-`)。
- 未改代码;firmware 产物与 `SHA256SUMS` 不变。

## 未覆盖

- Read RAW 在 433.92 MHz 的抓取/回放(315 已验证,路径相同);
- Sub-GHz 其它协议族(仅 EV1527/PT2262 Princeton 固定码)、Playlist/Jammer/Bruteforce;
- IR / NRF24 空口、BLE/WiFi 主机、距离/衰减、30 min soak。
