# 10 · 中文界面(主路线移植固件的显示层汉化)

状态:**实施中(2026-12-26)· Build/Host 见下 · Device 待插机验证**。
范围:把 Flipper32(ESP32-DIV V2 移植)的系统界面做成简体中文,落在
`firmware-flipper/` 的 overlay + patch,不 fork 上游、不刷 Flipper 原厂中文固件。

## 0. 结论与拍板

- **语言策略(用户 2026-12-25 拍板)**:固定中文,不做中/英运行时切换开关。
- **范围(用户拍板)**:核心壳 + 主应用分批;本批先覆盖核心壳(桌面/锁屏/设置/
  Loader/归档/对话框/通知/存储/电源)与主应用第一批(Sub-GHz、红外、NRF24、
  BadUSB、WiFi、BLE Spam、JS、U2F、时钟等)的静态 UI 文案。
- **实现位置**:显示层字典(Canvas 层查表 + 临时切字库),不逐文件改上游英文源码;
  译文集中在一个 TSV,字典/字库为生成物。
- **不复用整包**:Momentum-CN(Flipper 原厂 ARM 固件)不能运行在 ESP32-S3;
  可复用的是"内联中文 + Canvas 自动切中文字体 + 提交时子集化字库"的思路。

## 1. 实现

| 层 | 文件 | 说明 |
|---|---|---|
| 译文源 | `firmware-flipper/localization/zh_CN/zh-CN.tsv` | 英文原文→中文;`\n` 多行键自动补逐行词条 |
| 生成器 | `firmware-flipper/tools/zh_l10n_gen.py` | 生成 `zh_strings.c`(FNV-1a 64 排序表 + 中文池)与 `zh_font.c`(u8g2 子集) |
| 运行时 | `overlay/components/gui/zh_i18n.{c,h}` | `zh_translate()`、`zh_string_has_non_ascii()`;未命中回退英文 |
| 接入补丁 | `patches/0002-zh-localization.patch` | `canvas_draw_str` / `canvas_draw_str_aligned` / `canvas_string_width` 先翻译,命中非 ASCII 时切 `primary_zh`,画完恢复;`CMakeLists.txt` 加 3 个源文件 |
| 字库 | `overlay/components/gui/zh_font.c` | Fusion Pixel 10px proportional zh_hans 子集;`const` 进 flash,零堆分配、不依赖 SD |
| 字体许可 | `localization/zh_CN/OFL-FusionPixel.txt` | OFL 1.1;BDF 由 `tools/fetch_zh_font_tools.sh` 按固定源码 pin + SHA-256 获取 |
| 测试 | `tests/test_zh_l10n.py` | TSV 合法性/去重/冲突、生成物与源一致、字库覆盖全部非 ASCII 字符、gcc 编译 C 端查表跑全量词条 |

`apply.sh` 已改为按文件名顺序应用 `patches/*.patch`,保持幂等。

## 2. 验收口径

| 项 | 标准 | 证据 |
|---|---|---|
| **Build** | `build_div.sh` 通过;app 槽余量/大小增量记录;`zh_font.c`/`zh_strings.c` 编入 | 见 §4 |
| **Host** | `tests` 全绿(含新增 `test_zh_l10n.py`);`zh_l10n_gen.py --check` OK | 见 §4 |
| **Device** | RPC 截屏逐页检查:桌面/锁屏/设置列表/Loader/归档/Sub-GHz/红外/NRF24/BadUSB/WiFi/BLE Spam/JS/U2F/时钟;无溢出截断、无乱码/方块;按键导航正常;heap 不新增常驻分配 | **未做(设备未连接)** |
| **Unverified** | 中文像素字体在 128×64 逻辑屏上的可读性、长译文换行/截断、动态格式化串、外部 FAP 文案 | 见 §5 |

## 3. 边界与风险

1. **只命中完整字符串**:`snprintf` 拼出的动态串、`text_box` 加 `...` 截断后的子串、
   未收录的外部 FAP 文案仍为英文。逐页截图后按需补词条或少量源码级 `TR()` 补丁。
2. **布局**:10px 中文字高/字宽与原 8px 西文字体不同;可能挤占 128×64 菜单/对话框。
   优先缩短译文,不行再换 8px 子集字体(生成器支持换 BDF);必须上机确认。
3. **RAM**:字库与哈希表均为 `const` 只读数据,无动态分配;仍需 build 报告确认
   `.rodata`/镜像增量在 0x5F0000 槽余量内。
4. **设备不在线**:当前主机未检测到 ESP32-DIV(`/dev/ttyUSB*`/`ttyACM*` 无设备),
   本轮只能给 Build/Host,不能写成"已汉化完成"。
5. **许可**:Flipper32 本体 GPL-3.0;Fusion Pixel 为 OFL 1.1;公开分发前把两者写入
   第三方 Notice。

## 4. 构建与验证记录

2026-12-26(明细见 [`evidence/2026-12-26-flipper-zh-localization.md`](evidence/2026-12-26-flipper-zh-localization.md)):

- **Build PASS**:基线(仅 0001)`furi_esp32.bin` 3,007,472 B;中文版 3,045,696 B
  (`0x2E7940`,48% 槽),**增量 +38,224 B**;`primary_zh` 12,285 B(547 字形)+
  字典条目 13,104 B + 中文池 12,469 B,位于 DROM/IROM,无新增可变 RAM。
  产物在 `~/DSH/Dev/rf-lab/div-flipper-artifacts/zh-localization-2026-12-26/`。
- **Host PASS**:`zh_l10n_gen.py --check` OK(819 条);`tests` 20 tests OK(新增 4 个,
  含 gcc 编译 C 端查表全量词条);`apply.sh` 连续两次幂等。
- **Build 环境注意**:主机使用 IDF 5.4.1 + 5.5 Python venv + PlatformIO 的
  `xtensa-esp-elf`(GCC 14.2.0,`esp-14.2.0_20260121`,比 IDF 5.4.1 期望的
  `esp-14.2.0_20241119` 新一个补丁级)+ `IDF_MAINTAINER=1`;这是本地编译通过,
  不是精确工具链的发布构建。
- **Device 未执行**:主机无 `/dev/ttyUSB*`/`/dev/ttyACM*`,lsusb 无 DIV → 未烧录、未截屏。
- **Unverified**:10px 中文布局/截断/可读性、动态串、外部 FAP、功能回归/soak/heap、Notice。

## 5. 未完成项(按批)

- **S2 主应用剩余**:Sub-GHz 深层页面、红外子页面、NRF24 子页面、WiFi 子页面、
  JS 运行时/GUI 模块、时钟、外部 FAP 文案;覆盖率脚本按"源码 UI 字面量 vs 词条"统计。
- **S3 收口**:上机逐页截图验收、溢出修正、动态串补丁、30 min 回归、Notice。
