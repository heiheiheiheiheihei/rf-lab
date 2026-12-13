# 硬件:两块板,模块 4 根线

> 0.6.0 的 Wi-Fi/BLE UI 只用 ESP32-C3 内部射频,**不增加任何接线**;YS-RF34DL 仍是下面这 4 根。

状态:**现行** · 2026-11-24(接线表/图由 JSON 生成;PCB 底板未打样) · 上游规格:[`docs/00-mvp.md`](../docs/00-mvp.md) §3–4
**接线唯一源是 [`wiring.json`](wiring.json)**;本文件 §2 的表、`firmware/src/wiring_config.h` 与官网 SVG 都由它生成。改引脚先改 JSON,再跑 `python3 tools/gen_wiring.py`;不要手改生成物。

## 1. 物料

| 件 | 型号 / 规格 | 数量 | 备注 |
|---|---|---|---|
| 主控板 | ESP32-C3 0.42" OLED(SSD1306 72×40,SDA=GPIO5 / SCL=GPIO6,0x3C;原生 USB;4MB Flash) | 1 | 板载 OLED 由 0.5.0 驱动,见 §8 |
| 射频模块 | YS-RF34DL,315/433 编解码,STC15 主控,3.2×2.5×1.2cm | 1 | 串口 9600 8N1 |
| 天线 | 单芯,17–23cm(可卷) | 1 | 接模块天线焊盘/弹片 |
| 杜邦线 | 母-母,4 根 | 4 | VCC/GND/TXD/RXD |

模块标称:工作电压 DC 3.3–5V(宽压)、工作电流 17mA、发射 ≤10dBm、空旷 50–100m、室内 15–50m。

> 用 §10 的 PCB 底板时,这 4 根杜邦线由底板走线替代,不再需要;C3 板和模块仍可拔换。

## 2. 接线(就这 4 根)

<!-- WIRING:START -->
<!-- generated from hardware/wiring.json; do not edit -->
| 模块引脚 | 接到 ESP32-C3 | 方向 | 说明 |
|---|---|---|---|
| **VCC** | `3V3` | 电源 | 3.3V ONLY,不要接 5V |
| **GND** | `GND` | 地 | 必须共地,否则串口乱码 |
| **RXD** | `GPIO3` | ESP32 → 模块 | 交叉:GPIO3 TX → RXD |
| **TXD** | `GPIO4` | 模块 → ESP32 | 交叉:GPIO4 RX ← TXD |
<!-- WIRING:END -->

[抽象接线图 SVG](../web/art/hw-assembly.svg) · [竖版](../web/art/hw-assembly-m.svg)

> 图/表由 `hardware/wiring.json` 生成,不是手画:改线先改 JSON,再跑
> `python3 tools/gen_wiring.py`;**表、代码头、官网图必须一起变**。

## 3. 为什么是 GPIO3 / GPIO4

| GPIO | 本板上的实际用途 | 模块串口能用吗 |
|---|---|---|
| 3 / 4 | 空闲,且已引出排针 | ✅ 本方案用 |
| **5 / 6** | **板载 OLED 的 I2C(SDA/SCL),焊死在板上** | ❌ 不能挪;本方案给 OLED 用 |
| 18 / 19 | 原生 USB D−/D+(控制台) | ❌ |
| 20 / 21 | UART0(备用控制台) | ❌ 与命令行抢 |
| 8 / 9 | 板载 LED / BOOT 键(strapping) | ❌ 上电电平会被按键/灯影响 |
| 2 | strapping | ❌ |

## 4. 供电与电平:为什么是 3.3V(★ 上机前必读)

模块说明书两处自相矛盾:核心参数写 **3.3–5V**,引脚定义写 **VCC 4.5–5.5V**。
本方案选 **3.3V 直连**,理由:

1. **VCC 与逻辑电平必须一致**。5V 供电时模块 TXD 输出 5V,而 ESP32-C3 的 GPIO 绝对最大只有 3.6V —— 直连会打坏 GPIO4。
2. 反过来,ESP32 的 3.3V 高电平低于 5V TTL 的 VIH(≈3.5V),5V 供电时模块可能收不到可靠高电平。
3. 3.3V 下两侧天然匹配,**零额外器件**。

**2026-11-15 已按这个接法上机**:VCC 3V3 直连,模块收发、改波特率、应答全部正常,学习型遥控器也学到了发射码 —— 「3.3V 能工作」已证实;但**距离仍未测**,引脚定义下限 4.5V 的疑虑要靠距离数据才能彻底排除。

**升级路径(只在实测距离不够时走)**:模块改 5V 供电;`TXD → GPIO4` 串 **1kΩ/2kΩ 分压**(分压后 ≈3.3V);`GPIO3 → 模块 RXD` 经 **5V 缓冲**(74HCT1G125,VIH≈2.0V)或 **BSS138 双向电平转换**;共地。

**禁止**:

- 5V 直接进 GPIO3/GPIO4。
- 在没量 TXD 空闲电压前就把 TXD 接到 GPIO4。

## 5. 上电前检查表

| # | 检查 | 判据 | 不对时的后果 |
|---|---|---|---|
| 1 | 断电接线,VCC/GND 方向 | 目视 + 万用表通断 | 反接烧模块 |
| 2 | 模块 VCC–GND 电压 | **≈3.3V** | 低于 3.0V 可能不稳 |
| 3 | 模块 **TXD 空闲电压**(不接 GPIO4 时量) | **≈3.3V**(允许 3.0–3.5V) | >3.6V 绝不能接 GPIO4 |
| 4 | TXD/RXD 是否交叉 | 模块 TXD→GPIO4,模块 RXD→GPIO3 | 不交叉则完全没数据 |
| 5 | 天线已接 | 目视 | 不接只有 1–5m |
| 6 | 共地 | 万用表 VCC 与 GND 之间 3.3V | 乱码/丢帧 |
| 7 | 上电后串口有横幅 | `# RF-Lab fw=0.7.2` | 见 `firmware/README.md` 排障 |
| 8 | 上电后 OLED 初始化 | `# oled …: ok`,屏上出现状态页 | 查 0x3C/GPIO5/6;`DISP TEST 30` |

## 6. 天线

- 17–23cm 单芯线,尽量**竖直**;卷起来能用但会缩短有效长度、降低效率。
- 远离金属、电池、USB 线束和手;**不要**贴在模块 PCB 上盘成一团。
- 315M 波长 ≈95cm、433M ≈69cm,单芯 17–23cm 属短天线,靠模块本身的匹配网络工作;换更长/带底座天线前先确认接口。

## 7. 风险表

| # | 风险 | 后果 | 处理 |
|---|---|---|---|
| 1 | 3.3V 低于引脚定义 4.5V | 发射功率/距离不足 | 先按 3.3V 验证;不够走 §4 的 5V 改造 |
| 2 | 5V 直连 GPIO | 打坏 GPIO,甚至整板 | 禁止;TXD 必须实测 |
| 3 | 模块常带电、无发射硬门控 | 固件发出的每帧都是真发射 | 不用时拔 USB;不要在敏感场合带电联调 |
| 4 | 固定码本身可复制 | 复制成功 = 该设备不安全 | 只测自有设备;结论只对固定码成立 |
| 5 | 模块行为未公开(时长单位/应答时机) | 长发/停止/改波特率可能不按预期 | 每步看应答;`INFO` 的 stray/resync 计数是失败度量。长发 `0xFE`/停止 `0xFF` 已实测 |
| 6 | 天线不接 | 距离掉到 1–5m | 接天线再测距离 |
| 7 | OLED 批次差异(列偏移/COM 方向) | 画面偏移、裁切或镜像 | `DISP TEST 30` 目视;按实际改 `firmware/src/oled_panel.h` 的偏移/初始化行 |
| 8 | I2C 400kHz 在本板走线上不稳 | 花屏或 `flush_err` 增长 | 驱动会自动回退 100kHz;仍失败则查焊点/上拉 |

## 8. 板载 OLED(0.5.0 起驱动)

| 项 | 值 |
|---|---|
| 接口 | I2C0,**SDA=GPIO5 / SCL=GPIO6**,地址 `0x3C`,板载 3.3V,无需外部接线 |
| 控制器 | SSD1306 兼容,72×40 单色 |
| 显存窗口 | 列 **28..99**,页 **0..4**;MUX `0x27`;COM `0x12`;内部 IREF `0xAD 0x30` |
| 速率 | 400kHz 起,初始化失败自动回退 100kHz |
| 实测 | 整帧 361B ~8.6ms;`flush_err=0`(2026-11-15) |
| 验收 | `DISP TEST 30` 看四边/角块/文字;`DISP SHOW` 看 40 行 × 72 列 ASCII |
| 排障 | 黑屏先 `DISP ON`;仍黑 `INFO` 看 `present=yes`、`err`;地址/线序见上表 |

参数来源:U8g2 `u8x8_d_ssd1306_72x40.c`(EastRising 0.42")与 Zephyr
`boards/01space/esp32c3_042_oled` 的 DTS。**换屏/换批次先改 `oled_panel.h`,再重跑 `DISP TEST`**。

## 9. 接线图(展示用,抽象/非比例)

接线图不是产品照片,也不替代本文的引脚/供电表;它由接线表生成,只画功能块和 4 根线:

| 文件 | 内容 | 用途 |
|---|---|---|
| `web/art/hw-assembly.svg` | 宽图:两块功能块 + 4 根水平线 + 接线表 | 官网 §01、设备 UI `HW`(宽屏) |
| `web/art/hw-assembly-m.svg` | 竖图:ESP32 在上、模块在下 + 4 根垂直线 | 官网/UI 窄屏 |
| `web/art/hw-core.svg` | CORE-C3 引脚图:3V3/GND/GPIO3/GPIO4 + 保留脚 | 官网 §02 |
| `web/art/hw-rf.svg` | YS-RF34DL 引脚图:VCC/GND/RXD/TXD + 天线 | 官网 §02 |

- **唯一源**:`hardware/wiring.json`。它同时生成 `firmware/src/wiring_config.h`、
  §2 的表、`docs/00-mvp.md` §3 的表和上面 4 个 SVG。
- 改线:改 `wiring.json` → 跑 `python3 tools/gen_wiring.py` → 构建。不要手改生成物;
  `tools/host_test.sh` 和固件构建前都会跑 `gen_wiring.py --check`。
- 图只画**现役** CORE-C3 + YS-RF34DL;CC1101 / NRF24L01 / SI4463 / LR1121 是路线图,
  不要画进“现役链路”。
- 图中 `3.3V ONLY`、共地、GPIO3→RXD / GPIO4←TXD 必须与 §2/§4 一致;图不是比例图。
- 参考照片只用于核对几何与丝印,不提交到仓库;仓库里只有抽象矢量图。

## 10. PCB 底板(可选,2026-11-23)

> 设计、BOM、嘉立创下单与验证记录见 [`pcb/README.md`](pcb/README.md)。
> **已 DRC 通过、已出 Gerber;未打样、未上机。**

`pcb/` 把上面 4 根杜邦线固化成一块 60×80 mm、2 层、全直插的插座底板:

- **C3 板可拔**:J1(1×8)+ J2(1×7)标准 2.54 母座,两排中心距 **15.24 mm**;
- **模块可拔**:J3(1×4 母座)按 **VCC / TXD / RXD / GND**;板上已交叉
  TXD→IO4、RXD←IO3;
- J4 再引一组 `3V3/GND/IO3/IO4`;J5(1×16)引出全部剩余 GPIO 与电源;
- 4×M2.5 安装孔、2×天线/扎带孔;尺寸在嘉立创免费打板档内。

**首件先打** [`pcb/fab/check-1to1.pdf`](pcb/fab/check-1to1.pdf) **1:1 纸样**,
核对 15 个插座孔;跨距不是 15.24 mm 的批次需要改布局重画。打样/上机后把结果写进
`docs/evidence/`,不要把“DRC 通过”写成“已上机”。

## 11. 外壳(3 个 STL,待打样)

| 文件 | 件 | 尺寸 mm | 体积 |
|---|---|---|---|
| [`case-slim-base.stl`](case-slim-base.stl) | 底壳(腔体朝上,端口开孔) | 57.9 × 105.9 × 20.6 | 21.773 cm³ |
| [`case-slim-top.stl`](case-slim-top.stl) | 面框(大窗口 + 按键槽) | 57.9 × 105.9 × 6.0 | 7.726 cm³ |
| [`case-slim-slider.stl`](case-slim-slider.stl) | 侧滑键 | 4.2 × 11.0 × 4.4 | 0.142 cm³ |

三件合计 29.641 cm³(PLA ≈ 36.8 g),均免支撑、水密、可同盘。**首件走 FDM PLA**:

- **嘉立创 3D 打印**(`jlc-3dp.cn`,原三维猴)工程塑料 PLA-P:**0.2 元/g 起、2 元起步、全国包邮**,
  最快 12H → 3 件约 **¥8–15**,最便宜。树脂(SLA)9600 约 ¥16 / 8001 约 ¥29,首件不值得。
- **外发前必须跑** `python3 tools/case_check.py hardware/case-slim-*.stl`:平台硬线是
  「壁厚 >1.2mm、薄处 ≥0.8mm」,**自动报价不查壁厚、人工审图才查**。当前 base 前缘卡舌 0.36mm、
  slider 挂板 0.58mm **不达标**。
- **本轮(2026-12-13)按原图打,不修薄壁**:先拿实物验装配,薄壁断裂当已知风险接受;
  修模放下一轮。建议一次下 2 套,卡舌断了还有备份。
- 上传用 `hardware/print/`(落床居中版,已 gitignore):
  `python3 tools/case_check.py --normalize-out hardware/print hardware/case-slim-*.stl`。
- 报价明细、壁厚点位、首件验收表与未验证项:
  [`../docs/evidence/2026-12-13-div-case-print.md`](../docs/evidence/2026-12-13-div-case-print.md)。

外壳不是接线/供电的一部分,改外壳不动 [`wiring.json`](wiring.json)。
