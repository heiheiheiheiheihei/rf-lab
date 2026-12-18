# 07 · 外部参考吸收:Flipper Zero 固件(Sub-GHz)

状态:**参考台账(非规格、非计划)** · 2026-12-19 · 上游
`flipperdevices/flipperzero-firmware@17eb22ca34c9d2e31964431523ceb989e8a7322b`
(2026-12-16)**GPL-3.0** · 落点 `hw/esp32div` 分支(不含 `master` C3 主线)

> 本文只回答:拿了什么、怎么拿、哪些没拿、怎么验。
> 行为契约仍在 [`06-div-ui-contract.md`](06-div-ui-contract.md) / [`02-plan.md`](02-plan.md);
> 与它们冲突时以它们为准。许可登记在 `firmware-div/THIRD_PARTY_NOTICES.md`,
> 文件清单/接口在 `firmware-div/lib/flipper_subghz/README.md`。

## 0. 结论

1. **Sub-GHz 协议解码/编码不再自研**:DIV 直接引入 Flipper `lib/subghz` 的
   **36 个 Static OOK 协议** + blocks/registry,`.sub` Key/RAW 由同一套协议
   `deserialize`/`serialize` 处理。落在 `firmware-div/lib/flipper_subghz/`。
2. **只拿静态协议**:滚动码/动态协议(KeeLoq、SecPlus、Star Line、Nice Flor-S、
   Came Atomo、Somfy、Hay21…)、keystore/rainbow-table 依赖、`RAW`/`BinRAW` 协议
   全部排除;RF-Lab 不做滚动码克隆/重放(§3.4),`.sub` RAW 由本目录解析器直接处理。
3. **借了实现,没借平台层**:Flipper 的 CC1101 HAL / RMT / FlipperFormat 文件系统 /
   UI 不进 DIV;用最小兼容层(`furi.h`、内存版 `FlipperFormat`、`Stream`、
   `SubGhzEnvironment`)把协议代码接到 DIV 的 CC1101 边沿模型上。
4. **DIV 仍保留自己的 EV1527 通道**:YS-RF34DL 模块的"末位总是 1"归一化与合成回放
   不变;Flipper 解码作为第二解码器,结果写入 `.sub` Key 边车,非 EV1527 协议回放走
   Flipper encoder。
5. **许可已决定(2026-12-19,操作者)**:允许在 `hw/esp32div` 直接引入 GPL-3.0 代码;
   私有自用可行,**公开分发前必须整分支满足 GPL-3.0 并解决 RF24 × arduinoFFT 已知冲突**
   (见 `THIRD_PARTY_NOTICES.md`)。C3 主线仍不引入。

## 1. 上游事实(可核)

| 项 | 上游 | 对 DIV 的用法 |
|---|---|---|
| 协议目录 | `lib/subghz/protocols/` 56 个 `.c`(2026-12-16) | 取 36 个 `SubGhzProtocolTypeStatic` |
| 协议块 | `lib/subghz/blocks/{decoder,encoder,generic,math,const}` | 原样引入 |
| 协议注册表 | `lib/subghz/registry.*` + `protocols/protocol_items.*` | 换成 DIV 的 36 条子集 |
| `.sub` 格式 | `Protocol: <name>` / `Bit` / `Key`(8B 大端)/ `TE` / `Guard_time`;RAW 为 `RAW_Data:` 有符号 µs(正=high,0=停止,多行追加) | Key/RAW 解析与序列化 |
| 解码确认 | 接受 24-bit 后需要 **重复帧/guard** 才回调(Princeton 的 `last_data` 判重) | capture 结束喂完整边沿序列,不去重 |
| 编码 | 协议 encoder 产出 `LevelDuration` 列表,默认 `repeat=10`;`upload` 含 stop/guard | `Repeat` 强制 1,重复由 DIV `repeat` 参数控制 |
| 脉宽模型 | `LevelDuration`(level+µs)/ `int32 ±µs` 两种 | 接到 DIV 的 `(level, duration)` 边沿数组 |
| 许可 | 根 LICENSE = GPL-3.0;协议文件无独立声明 | 保留 LICENSE-GPL-3.0.txt,登记 NOTICE |

## 2. 落点与行为

| 能力 | 上游/兼容层 | DIV 落点 |
|---|---|---|
| 协议解码 | `divf_decode` / `divf_decode_iter` | `div_svc_subghz.cpp` capture 收尾(在 `keepBestFrame` 截断前,喂完整捕获 + 未结束段 + guard low) |
| 协议编码 | `divf_encode_key_cb` | `synthFlipper()`:抓到非 EV1527 协议时用 Flipper encoder 重生成回放波形 |
| `.sub` 读 | `divf_load_sub_cb` | `subghz.saved` 列表/回放接受 `.sub`(Key/RAW);`SUBGHZ SUBLOAD <name>` 免射频载入 |
| `.sub` 写 | decoder `serialize` → `sub_text` | capture 自动保存 `.bin` 时写同名 `.sub` Key 边车;`SUBGHZ FSUB <name>` 手写 |
| 协议名/键/位宽 | decoder serialize 的 `Protocol`/`Key`/`Bit`/`TE` | done 事件 JSON 增加 `proto/key/fbits`(旧 `code/pulses/...` 保留) |
| 兼容层 | FuriString/内存 FlipperFormat/Stream/Environment | `lib/flipper_subghz/{furi.h,compat.c,...}`(非上游,无 Arduino 依赖) |
| 端口修复 | `encoder_*_alloc` 未初始化 `encoder.front`(host ASan 复现越界读) | 36 个 vendored 协议 alloc 中补 `encoder.front = 0` |
| 解码过滤 | 错喂时解码器可能报 >64 bit/0 bit 的伪值 | wrapper 丢弃 `bits==0 || bits>64` 的序列化结果 |
| Sub-GHz jammer/brute | 上游 `subghz.cpp` 的 18 频点表、位宽/脉宽表与 LFSR taps | 抽到 `src/div_brute.h`(单一副本,旧 TFT 与新服务共用);`subghz.jammer`/`subghz.brute` 已接服务层,brute 帧模式直接调用 rc-switch 的 `RCSwitch::send` |

**协议选择**:36 条 = ansonic, bett, came, came_twee, chamberlain_code, clemsa,
dickert_mahs, doitrand, dooya, elplast, feron, gangqi, gate_tx, hollarm, holtek,
holtek_ht12x, honeywell_wdb, hormann, intertechno_v3, legrand, linear,
linear_delta3, magellan, marantec, marantec24, mastercode, megacode, nero_radio,
nero_sketch, nice_flo, phoenix_v2, power_smart, princeton, revers_rb2, roger,
smc5326。注册表顺序跟上游 `protocol_items.c` 一致(同位宽平局时先注册者胜);
`dickert_mahs` 用到上游的 `furi_string_set_n(string, source, offset, length)` 语义,
兼容层已按该签名实现。

## 3. 不吸收清单

| 不吸收 | 原因 |
|---|---|
| 动态/滚动码协议(13 个)与 keystore/rainbow-table | 超出 RF-Lab 范围(不做滚动码克隆/重放),且依赖 SD keystore |
| `RAW` / `BinRAW` 协议对象 | 依赖 Flipper storage/FlipperFormat 文件路径;DIV 用轻量 `.sub` RAW 解析器 |
| CC1101 HAL / RMT / DMA / furi_hal | 平台不同;DIV 已有带超时的 CC1101 SPI 边沿驱动 |
| Flipper 的 UI/场景/文件管理器/SubGhz app | 不相关;DIV 用 TFT/BLE/描述符 |
| Flipper 文件系统/Stream 全量实现 | 只需协议序列化用到的内存版子集 |

## 4. 验证口径与证据

- **Host**:`./firmware-div/tools/div_host_test.sh` 末尾编译 vendored C 库并跑
  `test/host/div_flipper_test.c`(36 协议、Key 编解码往返、RAW 解析、EV1527 时序 →
  Princeton、未知协议/空 RAW 拒绝;ASan/UBSan)。
- **Build**:`pio run -d firmware-div -e div` + `scripts/check_size.py`(记录 RAM/Flash)。
- **Device(免射频)**:串口 `SUBGHZ CODE` → `SUBGHZ FSUB t.sub` → `SUBGHZ SUBLOAD t.sub`
  → `subghz.saved list`;`ir.saved list`(不动发射)。真实空口抓帧→回放另记,需操作者在场。
- 证据文件:`docs/evidence/2026-12-19-div-flipper-subghz.md`。

## 5. 复现(只读参考,不入库)

```bash
git -c http.proxy=socks5h://127.0.0.1:10808 clone --depth 1 --filter=blob:none --sparse \
  https://github.com/flipperdevices/flipperzero-firmware /home/myf/DSH/refs/flipperzero-firmware
cd /home/myf/DSH/refs/flipperzero-firmware
git sparse-checkout set lib/subghz applications/main/subghz
git rev-parse HEAD   # 17eb22ca34c9d2e31964431523ceb989e8a7322b
```
