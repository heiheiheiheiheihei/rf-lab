# 2026-12-20 · Flipper 移植 round 2:30 分钟 soak、构建与可复现性

关联:[`../09-ref-flipper-port.md`](../09-ref-flipper-port.md) ·
[`2026-12-20-flipper-capability-matrix-r2.md`](2026-12-20-flipper-capability-matrix-r2.md) ·
[`2026-12-20-flipper-p0-soak30.md`](2026-12-20-flipper-p0-soak30.md) ·
[`../02-plan.md`](../02-plan.md) §5.10

状态:**Device PASS(round 2 终版固件 `9296fd23…21eb`)**。完成 `wlan` 无 PSRAM 裁剪编入、
U2F 应用启用、NRF24 自检/BadUSB bench 参数与 WiFi 缓冲/loader 预检调整后,重新跑完整
30 min soak:**1808.3 s / 196 轮 / 392 次应用启动 / 49 次菜单检查,RPC 失败 0、短截屏 0、
日志错误 0,末尾 `ping` 正常**;heap 启动最低 **83,032 B**、停止最低 **78,088 B**,
走势平稳无单调泄漏。

终版固件:`furi_esp32.bin` **3,007,904 B / `0x2DE5A0`**(48.31% of `0x5F0000`),
sha256 `9296fd235526d963434570f1562b40b3a22c4607eddf8f24fa7cee2925c921eb`
(ESP-IDF v5.4.1,`FLIPPER_BOARD=esp32div`)。静态区:
`.dram0.bss` 0x13450 = 78,928 B、`.dram0.data` 0x6e34 = 28,212 B、
`.iram0.text` 0x17a2b = 96,811 B。产物副本与 `SHA256SUMS` 已更新到
`~/DSH/Dev/rf-lab/div-flipper-artifacts/`。

## 1. 30 min soak

命令:

```bash
python3 firmware-flipper/device_soak.py --duration 1800 \
  --serial 80:45:6B:43:C1:E4 --uart /dev/ttyUSB0 \
  --log /tmp/div_soak_final.log --json /tmp/div_soak_final.json
```

产物:[`2026-12-20-flipper-round2-soak30.log`](2026-12-20-flipper-round2-soak30.log)(UART0 全文)、
[`2026-12-20-flipper-round2-soak30.json`](2026-12-20-flipper-round2-soak30.json)(JSON 汇总)、
[`soak30-end`](2026-12-20-flipper-round2-soak30-end.png)(结束桌面截图)。

| 项 | round 2 结果 |
|---|---|
| 开始 / 结束 | `2026-12-20 09:04:16` → `09:34:25` |
| 持续 | **1808.3 s**(完整 30 min) |
| 完成轮次 / 应用启动 | **196 轮 / 392 次**(18 个内置应用各 21–22 次) |
| 菜单检查 / 短截屏 / RPC 失败 | **49 / 0 / 0** |
| heap 启动最低 / 停止最低 | **83,032 / 78,088 B** |
| 首轮启动 / 末轮停止 free | 83,308 / 78,644 B |
| 日志错误(`Guru Meditation`/`panic`/`Backtrace:`/`Task watchdog`/`assert failed`/`Out of Memory`) | **0** |
| 末尾健康检查 | `final_ping = "ping"` |

- 与 P0 终版 soak(启动最低 95,652 / 停止最低 90,688 B,402 次启动)相比,round 2 的
  heap floor 低约 12.6 KB,与编入裁剪版 `wlan`/U2F 后的静态 `.dram0.bss` 增加一致;
  全程波形平稳(iter 10→190 `min_start_free` 83,044→83,032,`min_stop_free`
  78,716→78,088),无持续泄漏或重启。
- soak 覆盖的 18 个应用仍包含 `bad_usb`(正常无参数入口,`auto_run=false`)与 `js_app`;
  新增 `wlan` 扫描另行 3 轮循环验证(见 [`wlan-nopsram`](2026-12-20-flipper-wlan-nopsram.md)),
  `u2f` 另行枚举/INIT/PING 验证(见 [`usb-host`](2026-12-20-flipper-usb-host.md)),
  `nrf24` 另行 `selftest` 验证(见 [`nrf24-loop`](2026-12-20-flipper-nrf24-loop.md))。

## 2. 构建 / 主机测试 / 可复现性

- Build:ESP-IDF v5.4.1,`FLIPPER_BOARD=esp32div`,沙箱 `/tmp/fzres/f32/f32`,命令为
  `idf.py -B build_div_541 -DFLIPPER_BOARD=esp32div -DSDKCONFIG=build_div_541/sdkconfig
  -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.esp32div" build`;
  产物 3,007,904 B / `0x2DE5A0`,sha256 `9296fd23…21eb`。
- 主机测试:`python3 -m unittest discover -s firmware-flipper/tests -v` **16 tests OK**;
  `py_compile` 通过(`div_rpc.py`/`device_soak.py`/`device_js_stress.py`)。
- 可复现性:clean `/tmp/fz_verify` @ `e420310605410aa951ab03d65a410cc7aedb7277`,
  `firmware-flipper/apply.sh /tmp/fz_verify` 应用 overlay + 新 patch 成功且二次运行
  `patch already applied`;`git diff`(68 个 tracked 文件)与构建沙箱
  `/tmp/fzres/f32/f32` 完全一致;overlay(`board_esp32div.h`/`sdkconfig.defaults.esp32div`/
  `nrf24_selftest.c`/`targets/esp32div`)与沙箱逐文件一致;patch 可 `--reverse --check`。
- patch/overlay 同步:overlay 更新 `board_esp32div.h`(`BOARD_HAS_WLAN_APP 1`、
  `BOARD_WLAN_NO_PSRAM 1`)、`sdkconfig.defaults.esp32div`(WiFi 缓冲最小化)、新增
  `applications/main/nrf24/nrf24_selftest.c`;patch 重新由沙箱 `git diff` 生成(3,647 行)。

## 3. 边界

- soak 是 RPC 驱动 18 个内置应用的启停/菜单/截屏循环,不替代外设/空口/人工项目;
  `wlan`/`u2f` 深路径、IR/BLE 对端、触摸/蜂鸣器/WS2812 等仍按能力矩阵 r2 的未验项保留。
- 本轮未改 `docs/evidence/` 旧文件数值;新增结果全部写入本文件及同批新证据。
