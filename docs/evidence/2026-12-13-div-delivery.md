# DIV 0.8.0-div.14 交付核验(B5,2026-12-13)

契约:[`../06-div-ui-contract.md`](../06-div-ui-contract.md) v2.0(BLE-only)· 决策
[`../adr/ADR-004-div-ble-only.md`](../adr/ADR-004-div-ble-only.md) · 计划
[`../02-plan.md`](../02-plan.md) §5.9.2 B5。
上一版证据(上机):[`2026-12-12-div-ble-only.md`](2026-12-12-div-ble-only.md)。

## Build

```bash
~/.platformio/penv/bin/pio run -d firmware-div -e div     # 124.95 s, SUCCESS
python3 firmware-div/scripts/check_size.py
```

| 项 | 值 |
|---|---|
| RAM | **172,816 / 327,680 = 52.7%**(div.13 为 60.9%) |
| Flash(elf 用量) | **1,892,041 / 3,342,336 = 56.6%**(div.13 为 58.9%) |
| app 镜像 | **1,892,400 B / 3,342,336 B = 56.6%**(budget ≤70%,`check_size.py` OK) |
| `firmware.bin` sha256 | **`286059bc448d751f383c569eeb7a40e6769f1b21f4c02600523e0c8b207b419e`** |
| 构建指纹(嵌在 bin 里) | `DIV_BUILD=9481a58`(工作区干净,无 `+dirty`)、`DIV_UI=tft1` |
| 版本字符串 | `0.8.0-div.14`、`v1.7.2`(上游基数)、`RF-Lab-DIV`(BLE 广播名) |

**bin 与 2026-12-12 记录不同**(当时 1,892,416 B / `214bcf39…`):**唯一原因是 `DIV_BUILD`
指纹随提交变化**(div.14 之后 5 个文档/测试提交),不是功能改动;RAM/Flash 因此差 295 B 级。

BLE-only 的符号证据:

```text
divhttp: 0    DivHttp: 0    divnet: 0    DivNet: 0    divweb: 0
WebServer::: 47   ← 上游 legacy WiFi 攻击/扫描代码自带,不是 DIV 控制台
```

## Host

```bash
./firmware-div/tools/div_host_test.sh
python3 firmware-div/scripts/check_partitions.py
python3 -m unittest discover -s firmware-div/scripts -p 'test_*.py'
python3 tools/build_web.py --check
```

- 注册表:`OK: 49 tools, cats={wifi:11, ble:9, nrf:6, subghz:5, ir:3, rfid:8, gps:2, sys:5},
  danger={0:21, 2:16, 1:12}, legacy=37, desc=19013 B`
- `div_tools.h` 49 条一致、`ui_tokens.h` 19 色一致
- ASan/UBSan `div_core_test`:**0 failure(s)**
- 信封 JSON `OK: envelopes sane (hello/tools/state/caps/events/ack)`
- 分区表:`OK: DIV 8 MB table, app slots 0x330000, data end 0x800000`
- DIV 脚本单测:`Ran 5 tests ... OK`
- `build_web.py --check`:`exit=0`(`ui d8c61b45`、gzip 50,162 B、demo 213,931 B)

## Device

**本次未上机:主机上无 `/dev/ttyUSB0` 与 `/dev/ttyACM0`**(`ls` 均 No such file),
所以 0.8.0-div.14 的真机结果仍以 2026-12-12 那次记录为准
([`2026-12-12-div-ble-only.md`](2026-12-12-div-ble-only.md)):

- 烧录:备份 sha256 校验 → write/erase otadata/verify OK
- 启动:`[ble] init begin, free heap=184396` → `[ble] init done, free heap=135752` →
  `[ble] console service up, name=RF-Lab-DIV` → `[div] BLE-only console caps=0x27ff` → `[boot] ready`
- `UI INFO` / `BLE INFO` 两次读回 `UI active=1 screen=home ... heap=129752`、`BLE conn=0 mtu=23`
- **SD 仍失败**(`Card Failed cmd 0x00/0x01`、`f_mount failed (3)`),div.13 同样存在,与本次改动无关

本轮**只证明交付物可复现构建 + 主机门禁全绿**,不代表硬件验证。

## Tag / CI

| 项 | 值 |
|---|---|
| tag | `v0.8.0-div.14` |
| 分支 | `hw/esp32div` |
| CI | `.github/workflows/div.yml`(`DIV build`,ubuntu-latest,30 min) |
| 触发 | push 改到 `firmware-div/**` 即跑(本次 README/证据改动也在该路径下) |
| 运行 | run **49042722644** @ `189e4df` → **success**:Host tests (DIV scripts)、Contract + token gates、Core host tests、Check partition table、Build env:div、App size budget ≤70% 全绿 |
| 唯一注解 | `actions/cache@v4` / `actions/setup-python@v5` 跑在 Node 24 上的弃用提示(非失败) |

CI 只证明「锁定工具链上可编译 + 分区表/预算正确」,**不烧写、不代表上机验证**。
tag 指向其后的文档提交(只改 `docs/`,与 `189e4df` 的 `firmware-div/` 树相同)。

## Unverified

- **手机连 `RF-Lab-DIV` 的 BLE 控制未上机**(Android DIV target 代码/构建完成,Watch 同)。
- 中间 MTU(64/128/185)、与 legacy BLE spam/sniffer 并行未验。
- IR 发射未接真实家电;over-air replay 依赖 C3 的 YS-RF34DL(一次解码后失聪)。
- 37 个 LEGACY 工具仍是 `UNSUPPORTED`,只能 `OPEN LEGACY` 进旧菜单。
- 许可冲突(RF24 GPL-2.0-only × arduinoFFT GPL-3.0)未解,**公开 Release 仍 NO-GO**;
  `v0.8.0-div.14` 是分支 tag,不是公开 Release。

## 结论

**Build / Host:GO** —— 0.8.0-div.14 可复现构建,56.6% 镜像、主机门禁全绿、BLE-only 符号干净。
**Device:沿用 2026-12-12 上机结果**,本轮未复测(无设备)。
**公开 Release:NO-GO**(许可冲突未解决 + 手机 BLE 未上机)。
