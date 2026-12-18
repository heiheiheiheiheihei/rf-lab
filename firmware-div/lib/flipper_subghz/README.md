# flipper_subghz — Flipper Zero Sub-GHz 协议子集（DIV 分支）

**来源**：`flipperdevices/flipperzero-firmware`，commit
`17eb22ca34c9d2e31964431523ceb989e8a7322b`（2026-12-16），GPL-3.0（见
`LICENSE-GPL-3.0.txt`）。

**许可决定（2026-12-19，操作者）**：允许在 `hw/esp32div` 分支直接复用 Flipper
GPL-3.0 代码。私有自用可行；**公开分发前必须整分支满足 GPL-3.0 义务**，并先解决
`THIRD_PARTY_NOTICES.md` 里 RF24(GPL-2.0-only) × arduinoFFT(GPL-3.0) 的已知冲突。
C3 主线（`master`）仍保持清洁室策略，不引入本目录。

## 引入的文件

| 路径 | 来源（`lib/subghz/` 或 `lib/`） | 说明 |
|---|---|---|
| `types.h`、`registry.*`、`protocols/` | `subghz/` | 33 个 **Static** OOK 协议 + `base.*`；未改协议逻辑 |
| `blocks/` | `subghz/blocks/` | `decoder`/`encoder`/`generic`/`math`/`const` |
| `protocols/*.c` 的 `encoder.front = 0` | 本地端口修复 | 上游 `encoder_*_alloc` 用 `malloc` 后未初始化 `encoder.front`；本端口在 host ASan 下复现了越界读，现于每个 `alloc` 里清零 |
| `lib/toolbox/level_duration.h`、`float_tools.*`、`manchester_*` | `toolbox/` | 协议直接用到的纯 C 工具 |
| `furi.h`、`core/check.h`、`furi_hal.h`、`furi_hal_rtc.h` | 兼容层（非上游） | 最小 FuriString/断言/日志桩 |
| `lib/flipper_format/*`、`lib/toolbox/stream/stream.h`、`compat.c` | 兼容层（非上游） | 内存版 FlipperFileFormat、Stream、SubGhzEnvironment |
| `div_flipper_subghz.*`、`div_flipper_registry.c` | RF-Lab 适配（非上游） | 解码/编码/`.sub` 解析 API，Arduino-free |

**刻意排除**：滚动码/动态协议（KeeLoq、SecPlus、Star Line、Nice Flor-S、Came Atomo…）、
keystore/rainbow-table 依赖、`RAW`/`BinRAW` 协议、Flipper 的 UI/HAL/RMT/CC1101 驱动。
RF-Lab 不做滚动码克隆/重放（`docs/02-plan.md` §3.4），`.sub` RAW 文件由本目录的
解析器直接处理，不需要 Flipper 的 RAW 协议对象。

## 与固件的接口

`div_flipper_subghz.h` 提供：

- `divf_decode` / `divf_decode_iter`：把一段 `(level, duration)` 边沿序列喂给 33 个
  解码器，返回最高位宽的匹配（含协议名、key、bit 数、TE、`sub_text`）。
- `divf_encode_key_cb`：按 Flipper `.sub` Key File 用 **Flipper 自己的 encoder**
  生成一帧（`Repeat` 强制为 1，重复由调用方控制）。
- `divf_load_sub_cb`：解析 Key 或 RAW 的 `.sub` 文本；Key 走 encoder，RAW 直接转边沿。
- `divf_build_key_sub`：把解码器序列化出的 `.sub` Key 文本拷出。

固件接线在 `src/div_svc_subghz.cpp`：capture 结束先跑 Flipper 解码再跑 EV1527；
非 EV1527 协议回放用 Flipper encoder 重生成波形；自动保存时写 `.sub` Key 边车；
`subghz.saved` 列表/回放接受 `.bin` 与 `.sub`。

## 测试

```bash
./firmware-div/tools/div_host_test.sh
```

`test/host/div_flipper_test.c` 覆盖：33 协议注册表、`.sub` Key 往返、RAW 解析、
EV1527 波形 → Princeton 解码、encoder 重编码边沿一致、未知协议/空 RAW 拒绝。
