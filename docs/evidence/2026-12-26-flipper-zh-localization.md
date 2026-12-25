# 2026-12-26 · Flipper32 移植固件简体中文界面(显示层)

任务:把当前主路线(Flipper32 → ESP32-DIV V2)系统界面做成简体中文,**适配到当前项目**
(overlay + patch),不是给 Flipper 原厂固件刷 Momentum-CN 汉化包。
规格与边界:[`10-zh-localization.md`](../10-zh-localization.md)。

## Build

- 上游 pin:`Bacondude117/Flipper32@e420310605410aa951ab03d65a410cc7aedb7277`
  (工作沙箱 `rf-lab-div-flipper/.sandbox/flipper32-div`,不入库)。
- 应用:`./firmware-flipper/apply.sh .sandbox/flipper32-div` 连续跑两次:
  第一次 `patch already applied: 0001-esp32div-board.patch` + `applied 0002-zh-localization.patch`;
  第二次两条均 `patch already applied`(幂等)。
- 基线(仅 0001):`furi_esp32.bin` **3,007,472 B**,
  sha256 `594a1e82ee243d263597c1b315577b7a944a73ea2eefa772bf8f774b4bc2e5e5`。
- 中文版(0001+0002 + overlay 新文件):
  `furi_esp32.bin` **3,045,696 B**(`0x2E7940`,48% of `0x5F0000` 槽;51% free),
  sha256 `9c0af11eb48fed4b0981f207b85ebcc764fd9d6a4cc81682e0cb6e8c4059f3b7`。
  **增量 +38,224 B**(约 1.2% 槽),来自:
  - `primary_zh` 0x2ffd = **12,285 B**(u8g2 字体,547 个非 ASCII 字形 + ASCII)
  - `zh_lookup_entries` 0x3330 = **13,104 B**(819 条,16 B/条,按 FNV-1a 64 排序)
  - `zh_lookup_pool` 0x30b5 = **12,469 B**(中文池,每项 NUL 结尾)
  - 符号地址在 `0x3c29…`(ESP32-S3 DROM/flash)与 `0x420982dc`(IROM),无新增可变
    `.data/.bss`,运行时不分配堆。
- 产物:`~/DSH/Dev/rf-lab/div-flipper-artifacts/zh-localization-2026-12-26/`
  (`furi_esp32.bin`、`bootloader.bin`、`partition-table.bin`、`SHA256SUMS`);未覆盖既有
  `div-flipper-artifacts/furi_esp32.bin` 基线产物。
- 构建环境(本机):`IDF_PATH=~/esp/esp-idf-v5.4.1`;主机缺 IDF 5.4 自带 Python venv,
  用 `IDF_PYTHON_ENV_PATH=~/.espressif/python_env/idf5.5_py3.14_env` +
  `IDF_PYTHON_CHECK_CONSTRAINTS=0`;主机缺 IDF 5.4 期望的
  `xtensa-esp-elf esp-14.2.0_20241119`,用 `~/.platformio/packages/toolchain-xtensa-esp-elf`
  (GCC 14.2.0,`esp-14.2.0_20260121`,补丁级更新)+ `IDF_MAINTAINER=1` 放行;
  `ESP_ROM_ELF_DIR=~/.espressif/tools/esp-rom-elfs/20241011/`。CMake 的 WiFi 库补丁打印
  `Already patched at 0x2b5c, skipping`(该 IDF 库此前已打补丁)。
  **注意**:工具链不是 IDF 5.4.1 期望的精确版本,此构建为本地编译通过,不是"与官方
  IDF 5.4.1 工具链逐字节一致"的发布构建。

## Host

- `python3 firmware-flipper/tools/zh_l10n_gen.py --check`
  → `zh l10n OK: 819 entries`。
- `python3 -m unittest discover -s firmware-flipper/tests -v`
  → **20 tests OK**(原 16 + 新增 4:`test_zh_l10n.py`:词条合法性/去重、生成物与
  TSV 一致、字库覆盖全部非 ASCII 字形、gcc 编译 `zh_i18n.c`+`zh_strings.c` 对全部
  819 条做真实 C 查表,并验证未命中回退英文、NULL/非 ASCII 行为)。
- 生成物统计:819 条词条(含多行词条自动补出的逐行词条;核心壳 + 主应用第一批
  静态 UI),547 个非 ASCII 字形,`zh_font.c` 36,514 B 源文件。

## Device

**未执行**。主机当前无设备:`/dev/ttyUSB*`、`/dev/ttyACM*` 为空,`lsusb` 无
`10c4:*`/`303a:*`/`0483:*`;因此没有烧录、没有 RPC 截屏。
待设备接入后按 [`10-zh-localization.md`](../10-zh-localization.md) §2 的页面清单验收:
桌面/锁屏/设置(L Power/Storage/Desktop/Sound & Display/Interface)/Loader/归档/
Sub-GHz/红外/NRF24/BadUSB/WiFi/BLE Spam/JS/U2F/时钟,并记录该固件 sha256。

## Unverified

- 中文 10px 字高/字宽在 128×64 逻辑屏上的实际观感、菜单/对话框截断与换行(可能需
  缩短译文或改用 8px 子集字体)。
- 动态格式化字符串(`snprintf` 拼出的结果)、`text_box` 加 `...` 截断后的子串、
  未收录的外部 FAP 文案仍是英文;需要逐页截图后补词条/少量源码级 `TR()` 补丁。
- 本批覆盖是"核心壳 + 主应用第一批",**不是全量汉化**;剩余页面见规格 §5。
- 与上一版固件(round 4 `b8f8dff4…09c7`)的功能回归、30 min soak、heap 水位均未在本轮
  重跑;本轮只记录代码/镜像增量与主机测试。
- 公网/发布前需把 GPL-3.0 + Fusion Pixel OFL 1.1 写入第三方 Notice。
