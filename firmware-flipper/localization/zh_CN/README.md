# 简体中文界面(ESP32-DIV · Flipper32 移植)

目标:把当前主路线的 Flipper 系统界面做成中文,但**不 fork 上游、不刷整包**,只用
`firmware-flipper/overlay` + `patches/0002-zh-localization.patch` 接入。

## 方案(显示层翻译 + 编译期字库)

- 上游英文源码不改;`components/gui/canvas.c` 的 `canvas_draw_str`、
  `canvas_draw_str_aligned`、`canvas_string_width` 在绘制/量宽前调用
  `zh_translate()`。
- `zh_translate()` 以英文原文的 FNV-1a 64 哈希在只读表里查中文,命中则返回中文池
  指针;未命中返回原字符串(自动回退英文)。
- 命中的中文在绘制前临时切换到 `primary_zh`(u8g2 字体),画完恢复原字体。
  字库是 Fusion Pixel 10px 的子集,只含 ASCII + 译文实际用到的汉字,编译进 flash
  (`const`),**不占堆、不依赖 SD 卡**。
- 译文里含 `\n` 的词条会同时生成逐行词条,因为 Flipper 的 `elements_multiline_text`
  等控件会按行拆开绘制。

## 文件

| 路径 | 作用 |
|---|---|
| `zh-CN.tsv` | **唯一译文源**:`英文原文<TAB>简体中文`;`\n` `\t` `\r` `\e` `\\` 转义 |
| `OFL-FusionPixel.txt` | 字体许可(SIL OFL 1.1) |
| `zh_font_chars.txt` | 当前字库覆盖的非 ASCII 字符表(生成物) |
| `../../tools/zh_l10n_gen.py` | 生成 `overlay/components/gui/zh_strings.c` 与 `zh_font.c`;`--check` 校验 |
| `../../tools/fetch_zh_font_tools.sh` | 仅在需要重造字库时下载 BDF 并编译 `bdfconv` |
| `../../overlay/components/gui/zh_i18n.{c,h}` | 运行时查表(`zh_translate`、非 ASCII 检测) |
| `../../overlay/components/gui/zh_strings.c` | 生成物:排序哈希表 + 中文池 |
| `../../overlay/components/gui/zh_font.c` | 生成物:`primary_zh[]` 字库 |
| `../../patches/0002-zh-localization.patch` | `canvas.c` 接入 + `CMakeLists.txt` 加源文件 |

## 增改译文

1. 编辑 `zh-CN.tsv`(键必须与传进 `canvas_draw_str*` 的完整字符串一致;含 `\n`
   的多行键与译文行数必须一致)。
2. 重新生成:
   ```bash
   python3 ../../tools/zh_l10n_gen.py
   # 若新增了汉字,再重造子集字库:
   ../../tools/fetch_zh_font_tools.sh
   python3 ../../tools/zh_l10n_gen.py --font \
       --bdf ../../../.sandbox/zh-tools/fusion-pixel-10px-proportional-zh_hans.bdf \
       --bdfconv ../../../.sandbox/zh-tools/bdfconv
   ```
3. 校验:`python3 ../../tools/zh_l10n_gen.py --check`,以及
   `python3 -m unittest discover -s ../../tests`(含 C 端查表实测)。

构建本身不需要 BDF/`bdfconv`:生成物已入库,`apply.sh` 直接复制进上游 checkout。

## 已知边界(未验前不要当作已完成)

- 画布层只能命中完整字符串;`snprintf` 拼出的动态串、被 `...` 截断的子串、
  未收录的第三方 FAP 文案仍显示英文。
- 中文 10px 字高/字宽与原 8px 西文字体不同,128×64 逻辑屏上的换行/截断/对齐
  需上机截图验收;溢出时优先改短译文,其次换 8px 字体。
- 区域/单位/时间格式等 `locale` 服务值未改;只翻译显示文本。
- 译文来源:核心壳与主应用第一批为本项目新写;思路参考
  [kalicyh/Momentum-Firmware-CN](https://github.com/kalicyh/Momentum-Firmware-CN)
  (GPL-3.0)的"Canvas 自动切中文字体"方案,未直接复制其源码/译文。
- 字体:[Fusion Pixel](https://github.com/TakWolf/fusion-pixel-font) 10px
  proportional zh_hans(BDF 由 `fetch_zh_font_tools.sh` 按固定 SHA-256 获取),
  SIL OFL 1.1,见 `OFL-FusionPixel.txt`。
