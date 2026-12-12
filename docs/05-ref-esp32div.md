# 05 · 外部参考与方案:ESP32-DIV V2.0 × RF-Lab UI

状态:**调研 + 方案 v4(2026-12-05)**,**RF-Lab 的 ESP32-DIV 硬件分支**;
**全量功能覆盖**(含攻击类);**取消远程镜像**
硬件 **V2.0 已上机**(R1 实测见 §1.4;`hw/esp32div @ 13d2b6b`);上游 `cifertech/ESP32-DIV@main` v1.7.2(Release 2026-08-06)
基线:`master 9f958f8` + 工作区(对外 0.7.2;0.8.0 M1a 仅主机/构建)

> 本文回答四件事:上游是什么、RF-Lab 的 UI 优势具体是什么、全量功能怎么结合、先做哪一步。
> 规则仍在 [`00-mvp.md`](00-mvp.md)(射频)/ [`01-ui.md`](01-ui.md)(UI)/ [`02-plan.md`](02-plan.md)(计划);
> 冲突时以它们为准。**本文是调研/方案,不是规格;真正开工时才按 §6.5 把上游代码放进
> `firmware-div/`,并保留 MIT 声明。本文不改变 0.7.2/0.8.0 的 gate。**
>
> **版本:** v4(2026-12-05)。定位 **RF-Lab 的 ESP32-DIV 硬件分支**;C3 主线与 RF-Lab 原方案
> 全部保留;49 个工具全量;**取消远程镜像**,改「工具描述符 + 原生面板」;Web/Android/Watch 三端。
>
> **⚠️ 2026-12-12 传输决定([ADR-004](adr/ADR-004-div-ble-only.md)):** DIV 取消
> **AP/STA、HTTP/SSE 与设备内置 Web**,外部控制只剩 **BLE**(广播名 `RF-Lab-DIV`)+ TFT 本地界面,
> 固件更新只走 USB。本文 §5.2(Web/APP 面板)、§5.4(三端)、§6、§7 里程碑与 §11 待拍板里凡是
> 「HTTP/SSE、`/api/*`、AP+STA、工具页」的写法均为 **div.13 历史**,现行契约只看
> [`06-div-ui-contract.md`](06-div-ui-contract.md) v2.0 与
> [`02-plan.md`](02-plan.md) §5.9。

## 0. 结论(先看)

**定位(先看):** 本文的 DIV 方案是 **RF-Lab 的 ESP32-DIV 硬件分支**,不是独立产品、不替换 C3 主线。
它是「仓库分支 + 构建目标」,不是把 RF-Lab 的 IDF 固件整体重写到 DIV(那是方案 B,16–24 个月)。
DIV 分支仍以 DIV Arduino 代码为基座(49 个工具不重写),通过共享 `web/`、客户端与契约与主线对接。

| 保留(不变) | 说明 |
|---|---|
| **C3 主线** | 0.7.2 验证收尾、0.7.3 一键 OTA、0.8.0 模块抽象、0.9.0 MQTT/HA、1.0;DIV 分支不改这些 gate |
| **RF-Lab 原方案** | Web/BLE/Android/Watch/TUI、码库、双槽 OTA、主机测试/CI;DIV 只做「第二个硬件目标」 |
| **DIV 技术方案** | TFT 全量重皮 + 工具描述符/通用面板 + BLE 三端;**不做远程镜像** |
| **`master`** | 仍是 C3;DIV 代码在 `hw/esp32div` 分支,合并不冲突 |

| 分支新增 | 说明 |
|---|---|
| **`firmware-div/`** | DIV 固件/驱动/TFT/描述符;独立构建目标 `div` |
| **分支 CI** | `div-build` 编译+体积门;不进入 `master` 的 required checks |
| **分支发布** | tag `v<ver>-div.<n>`;C3 的 Release/tag 不受影响;不混发资产 |

1. **全量覆盖是目标**:新 UI 覆盖官方 **49 个工具 / 8 大类**,包括 WiFi Deauther、Beacon Spammer、
   BLE Spoofer、NRF Proto Kill/MouseJack、SubGHz Jammer/Brute、RFID Disrupt 等。
   旧菜单保留为 LEGACY 兜底,不是发布门槛。
2. **路线选 A++:三层,不靠远程镜像。**
   - **① TFT 全量重皮**:设计系统 + 首页/导航/组件 + 49 个工具页迁移(射频逻辑不动);
   - **② 工具描述符 + 通用面板**:每个工具声明 `params/actions/status/stream`,Web/APP/手表
     用同一套渲染器生成原生界面;高频工具再换专用面板;
   - **③ BLE 控制 + 三端**:Web(HTTP/SSE)、Android(WebView + BLE/WiFi)、手表(BLE 简化遥控)。
3. **为什么取消远程镜像**:读屏(ILI9341 0x2E)与输入注入会长期和 SPI/触摸争用,帧率只有 1–2 fps,
   手机上看的是 320×240 的放大版,不是 RF-Lab 的原生交互;维护成本高、体验上限低。
   改用**描述符驱动的原生面板**,既覆盖全量,又是真正的 RF-Lab 交互。
4. **为什么描述符能覆盖 49 个工具**:不为每个工具写一套 UI,而是为每个工具声明
   `id/name/params/actions/status/stream`;通用渲染器统一出「参数 + 开始/停止 + ARM + 状态 + 日志」。
   高频 12 个工具再写专用面板(扫描表、频谱、波形、地图);其余工具用通用面板即可用。
5. **TFT 仍先做**:设备端 49 页重皮是「不拿手机也能用」的基础,也是视觉基线;
   Web/APP 的描述符面板复用同一套 token,不复制布局。
6. **三端同契约**:三端共用 `hello.tools/caps`、`state`、`event`、`cmd`。
   **APP 加载同一份页面**;**手表只做简化遥控**,不做全量 UI、键盘、OTA;复杂界面回手机/网页。
7. **MVP 分层**:MVP-1(Web 核心 + TFT/Top12)R1–R5 约 **12–16 周**;
   +Android R1–R7 约 **18–22 周**;+手表 R1–R8 约 **22–28 周**;
   全量描述符/专用面板 +R9–R10 约 **6–9 个月**。
8. **硬约束不变**:① 功能是 `while` 独占循环;② app 槽已用 **53.9%**(8 MB 表,余 1,541,424 B);
   ③ 512 KB SRAM、BOM 无 PSRAM;④ V2.0 的 PCF/I²C/触摸批次差异(本机未复现,见 §1.4)。
9. **边界只剩「授权使用」**:保留上游合规提示,只测自有/授权设备;是否把攻击类写进官网
   是**文案决策**,不是功能门槛。许可仍要先定(§10):RF24 = GPL-2.0,合并分发有 GPL 义务。

## 1. 上游事实(2026-12-05 复核)

### 1.1 硬件

| 项 | ESP32-DIV V2 | 对 RF-Lab 的意义 |
|---|---|---|
| MCU | **ESP32-S3-WROOM-1U-N16**:16 MB Flash,**BOM 型号无 PSRAM**(待 `flash_id` 确认) | 比 C3 的 4 MB/400 KB 宽裕;没有 PSRAM,大缓冲仍要省 |
| 显示 | 2.8" **ILI9341** 240×320,SPI:`SCK36/MOSI35/MISO37/CS17/DC16/RST EN/BL7`,横屏 `TFT_ROTATION=2` | 板上已有屏;320×240 横屏 |
| 触摸 | **XPT2046** 电阻屏,与 TFT 共用 SPI,`CS18`,无 IRQ;`TOUCH_SHARES_TFT_SPI` | 单点、无多点手势;适合「大按钮 + 翻页」,不适合手机式滑动 |
| 按键 | **PCF8574** I²C 扩展(UP/DOWN/LEFT/RIGHT/SELECT);上游只扫 0x20–0x27 + 默认 8/9 | V2.0 地址/引脚有差异,见 §1.4 |
| Sub-GHz | **CC1101**:SPI `12/11/13`,CS `5`,GDO0 `6`,GDO2 `3` | 与 RF-Lab 0.8.0 的 CC1101 同芯片,但驱动库不同(SmartRC) |
| 2.4G | **3× NRF24L01**:SPI 共用,CE/CSN `15/4`、`47/48`、`14/21` | 三路可做频谱/多通道;与 IR/GPS 有引脚冲突 |
| 存储 | microSD:SPI 共用,CS `10`,CD `38`;**设置也存 SD**(`/settings.json`) | profile/日志可落 SD;但无 SD 时设置/校准不持久 |
| 红外 | RX `21`,TX `14` | **与 NRF24 #3 冲突**,二者不能同时用 |
| GPS | 未实测:文档写 `47/48`,源码 V2 默认 `5/6` | 本机无 GPS;未测前不写死与 NRF #2 的冲突 |
| RFID/NFC | 固件有菜单,官方 shield **未列** PN532 | 同上,按「硬件在位」能力门 |
| 电源 | IP5306 充电/升压;电池分压 ADC `2`;`CP2102` USB 串口;电池座 **2 针 1.25 mm**(待实物确认) | 电池 UI 可做;蜂鸣器与 ADC 共用 GPIO2 |
| 灯/背光 | WS2812 `1`,背光 `7`(PWM) | 状态灯/呼吸灯可复用 |
| 结构 | 主板 + 20-pin pogo shield;官方 shield = 3×NRF24 + CC1101 + IR | 模块化;天线/供电是整机约束 |

### 1.2 固件与分区(解析自上游 `docs/firmware/ESP32-DIV-v2-v1.7.2-merged.bin`)

| 分区 | 偏移 | 大小 |
|---|---|---|
| nvs | 0x009000 | 20 KB |
| otadata | 0x00E000 | 8 KB |
| app0 | 0x010000 | **1920 KB** |
| app1 | 0x1F0000 | **1920 KB** |
| spiffs | 0x3D0000 | 128 KB |
| coredump | 0x3F0000 | 64 KB |

- **双 OTA 槽已经存在**(app0/app1 + otadata),与 RF-Lab 的 0.7.3 方向兼容。
- 表只用到 **4 MB**;N16 的另外 **12 MB 未分配**(`0x400000` 之后无分区)。要利用必须重分区 + USB 重烧。
- app 镜像:**1,743,424 B**,占 1,966,080 B 槽的 **88.7%**;整机 merged bin 1,808,960 B。
- **R1 实测(2026-12-05):本机原固件不是 v1.7.2,而是 `v1.9.1 SilentFOX`;实际分区是标准
  8 MB 表 → app0 `0x10000/0x330000`(3264 KB)、app1 `0x340000/0x330000`、spiffs
  `0x670000/0x180000`(1536 KB)。与上表 4 MB 表不同;烧写/重分区前以设备实测表为准。**
- **R2 构建已对齐该 8 MB 表**:`partitions-div.csv` 改成设备实测表,`scripts/check_partitions.py`
  在构建前校验;clean build **1,800,912 / 3,342,336 B = 53.9%**,余 1,541,424 B(见 §6.3)。
- **R2 已上机**:`env:div` 首次在 `[boot] ready` 后 `statusBar` stack canary panic(V2 电池 ADC
  255 + 2048 B 栈),补丁 `patches/0002` 后启动通过并稳定运行 60 s;详见 evidence §1.9。
- 固件栈:Arduino + TFT_eSPI + NimBLE + RF24 + IRremoteESP8266 + PCF8574 + XPT2046 +
  ArduinoFFT + SmartRC-CC1101 + ArduinoJson;单 `.ino` **169 KB** + `wifi.cpp` 298 KB +
  `bluetooth.cpp` 263 KB 级别的单体。
- **架构事实**:`loop()` 只做按键/状态栏;每个功能在菜单分支里用
  `while (current_submenu_index == N && !feature_exit_requested) { Feature::loop(); }` 独占运行。
  **功能运行期间没有主循环**,Web 服务不能「顺带」跑。
- `WebServer server(80)` 只服务 Captive Portal / Karma 页面;**没有 `/api/*`**。
- OTA:官方只有「从 SD 更新固件」(`Update.h`),没有浏览器上传 / token / SHA-256。
- 无主机测试、无 CI;上游 **4.4k stars / 590 forks / 160+ open issues/PR**,活跃但单体、回归靠手。

### 1.3 官方 UI 现状(为什么「不如 RF-Lab 好看、交互不方便」)

上游 v1.7.x 已经做过 UI overhaul,不是没有 UI 框架:

| 已有 | 说明 |
|---|---|
| 主菜单 | 8 个图标格:WiFi / 2.4GHz / More / Settings / Bluetooth / SubGHz / Tools / About |
| 子菜单 | 2–12 项,分页;底部 `Main Menu` / `Next Page` |
| 功能页 | 每个功能自己 `tft.*` 画图(全仓库 500–800 处/文件),布局各写一套 |
| 组件 | `FeatureUI` 底部按钮、通知弹窗、进度、页脚;`KeyboardUI` 全屏键盘 |
| 主题 | `Theme.cpp` + `SettingsStore`:深/浅色、7 种强调色、亮度 |
| 触摸 | 五宫格触摸导航条(可关);XPT2046 校准页 |
| 系统 | 状态栏任务、背景 WiFi/BLE 扫描、串口终端、SD 文件管理器 |

**差距不在「有没有组件」,而在下面这些:**

| 维度 | 现状 | RF-Lab 的做法 |
|---|---|---|
| 视觉 | 图标/颜色/字号/间距各页不一致;默认 5×7/8×8 字体 | 一套 token、0 圆角、面板角标、等宽数据 |
| 信息架构 | 8 格 → 子菜单 → 功能页,「More」里再套一层 | 首页 + 最近/收藏 + 搜索,2 次点击到工具 |
| 触控 | 小行、双击/误触、电阻屏手势不稳 | 44px 主按钮、页脚常驻、键盘可达 |
| 状态 | 状态栏只有电池/WiFi/BLE/SD | 状态条 + 事件台 + 遥测 + 最近信号 |
| 能力 | 菜单项永远在,硬件不在也画按钮 | `caps` 驱动启用/禁用,空舱有文案 |
| 远程 | 没有 Web/API;只能在本机点 | 同一页跑 HTTP/SSE、BLE、TUI、手表 |
| 数据 | SD 上的私有二进制/JSON;无统一库视图 | 码库/名称/分组/搜索/编辑 |
| 升级 | 只从 SD 刷;无进度/校验/回滚 UX | 双槽 + token + SHA-256 + 页面进度(0.7.3 规划) |
| 中文 | 屏上只有英文;无 CJK 字库 | 浏览器中文;设备端只英文 |

> **期望管理(关键):** 320×240 的 65K 色 TFT **不可能变成浏览器**。目标不是像素级复刻 RF-Lab,
> 而是**同一套设计语言 + 更大的触控目标 + 更短的操作路径**。取消远程镜像后,
> 手机/手表是**原生重排**,不是「把 TFT 放大」。

### 1.4 V2.0 已知差异(必须上机确认)

KILAZ(V2 分支)记录(**2026-12-05 本机实测未复现,见下方 R1 实测**):

| | V2.0 | V2.1 |
|---|---|---|
| PCF8574 地址 | **0x20** | 0x27 |
| I²C 引脚 | **不固定** | 8(SDA)/9(SCL) |
| 按键稳定性 | 不稳定,常回退 touch-only | 正常 |
| 额外 I²C 设备 | **0x55(疑似 EEPROM)** | 无 |

官方 `initPcf8574Buttons()` 只 `Wire.begin()`(S3 默认 8/9)并扫 **0x20–0x27**,**不扫引脚组合**;
所以部分 V2.0 机器上 PCF 找不到 → 按键不可用,只能触摸。KILAZ 的做法是**扫多组 I²C 引脚 + 地址**,
找不到就 touch-only。**这是 R1 的第一项体检**;本机(2026-12-05)未复现该差异——PCF 固定 8/9 +
0x20、五键 **20/20**(见下方 R1 实测),「触摸优先」是产品取舍(触控目标更大、不依赖批次),
不是本机按键不可用的结论。

#### R1 实测(2026-12-05,本机 V2.0,16 MB)

| 项 | 实测 | 对假设的修正 |
|---|---|---|
| PCF8574 | **0x20,SDA=8 / SCL=9**;写 `0x00`/`0xFF` 回读正确 | 本机引脚固定为 8/9,未复现「不固定」 |
| 额外 I²C | **0x75 = IP5306** | **不是 0x55/EEPROM**;电池遥测走 0x75 |
| PCF 按键 | **PASS**:LEFT/RIGHT/DOWN/SELECT/UP 各 **20/20**(120 s);早先未按时恒 `0xFF`,不是总线故障 | 五键可用;仍以触摸为主交互 |
| 触摸 | XPT2046 **PASS**;校准 `276,3523,217,3467,6`;角点误差约 ±4 px;中心 10 次漂移 ±3 px | 触摸可用;校准值见 evidence |
| Flash / PSRAM | **16 MB / 无 PSRAM** | 与 BOM 一致 |
| 原固件 | **v1.9.1 SilentFOX** | 不是 cifertech v1.7.2 |
| 分区 | 8 MB 标准表:app0 `0x10000/0x330000`、app1 `0x340000/0x330000`、spiffs `0x670000/0x180000` | 与 §1.2 的 4 MB 表不同 |
| CC1101 | **VERSION `0x14`**,433.920 MHz 回读,RX RSSI **-96.5 dBm**;**C3 互测 433M 收发闭环 PASS** | 在位可用,TX/RX 都验过 |
| NRF24 | **#1/#2/#3 均在位**;`nrfdiag` 三路 1/4/8 MHz 全 OK;**#1→#2 100/100、#3→#1 100/100、#2→#1 4/100**;#3→#2 100/100 | 2.4G 三路在位;#2 发射边缘;#1 早期 FAIL 为 CS 争用 |
| S3 WiFi/BLE 2.4G | C3 监听:DIV AP beacon ~10/s、RSSI -50;BLE `-58 dBm` | S3 2.4G TX 成立;C3 不能解 NRF24 |
| 电池 | IP5306 0x75 可读;stock 报 **4.20 V / Charging YES**;GPIO2 ADC `674 mV`;万用表未测 | **没有「电池 ADC 2」**;电池走 IP5306;**本机无电芯 → R1-9=N/A(21:30)**;3.00/4.20 V 是无电池 USB 读数 |
| SD | **PASS**(探针 1 MHz):14.8 GB、`cardType=3`、挂载/列目录/写读 OK;`CD38` 热插拔 0/1;**stock 4 MHz 挂载失败** | 卡/硬件正常;stock 初始化需降速/重试 |
| IR | RX NEC `0xFD00FF`/`0xFD08F7`;TX GPIO14 手机相机可见闪烁 | **PASS** |
| WS2812 | GPIO1 红/绿/蓝/灭目视正常 | **PASS** |
| BLE / WiFi | **C3 互测 PASS**:MTU **247**、5 次错 PIN 自动断开、AP+Ble 同时连(C3 STA `192.168.4.2`,RSSI -50);DIV 连接时 heap 203,296 | 服务器 `onConnect` 里 MTU 读到 23 是交换前默认值;R6 要用交换后值 |

> 结论:**五键 + 触摸都可用,能力按实测启用**;触摸仍作为主交互(按键只作辅助)。「电池 ADC 2」
> 「0x55 EEPROM」两条假设在本机不成立,新 UI 不能按它们做电源/PCF 逻辑。SD 在 stock 4 MHz
> 初始化失败、探针 1 MHz 成功,产品基线要带降速/重试。

> **2026-12-05 21:30 更新(evidence §1.12–§1.14):** NRF #1 冷启动 `begin=1`,三路在位(§1.13);
> **电池:R1-9 = N/A**——本机**无电芯**(拔 USB 立即断电),IP5306 只报 USB/充电,3.00/4.20 V 是
> 无电池 USB 读数,`caps.battery=unsupported`;SD 1 MHz 修复(补丁 0003)已上机
> `[SD] mounted cs=10 @1000000Hz`;**R1 gate = GO(有条件)**。

### 1.5 引脚互斥(能力矩阵的硬输入)

| 资源 | 引脚 | 冲突 |
|---|---|---|
| NRF24 #1 | CE15 / CSN4 | **在位 PASS**(§1.13):冷启动 `begin=1`;早期 FAIL 是其他 CSN 未拉高 |
| NRF24 #3 | CE14 / CSN21 | **IR TX14 / RX21**:IR 与 NRF3 互斥 |
| NRF24 #2 | CE47 / CSN48 | GPS 引脚未定(文档 47/48 vs 源码 5/6);本机无 GPS |
| 电池遥测 | **IP5306 0x75**(I²C 8/9) | **不是 GPIO2 ADC**;上游 V2 `BATTERY_ADC_PIN=-1`;**本机无电芯 → `unsupported`**;3.00/4.20 V 是无电池 USB 读数 |
| 蜂鸣器 | 默认 `-1`(未配) | 不要把 GPIO2 当蜂鸣器/电池 ADC;实测 GPIO2 ADC 674 mV 无电池意义 |
| PCF8574 | I²C 8/9,0x20 | 与 IP5306 共用 I²C;两者可共存 |
| TFT / 触摸 | 35/36/37 + CS17/18 | 共用 HSPI;切 SD/CC1101 时要重新选通 |
| SD / CC1101 / NRF | 11/12/13 | 共用 SPI;每设备独立 CS;SD 需 1 MHz 初始化(stock 4 MHz 失败;补丁 0003 已上机) |

> 这不是「软件没写好」,是**同一块板不能同时拥有全部能力**。UI 必须按能力启用/禁用,
> 否则就会做出「按钮在、功能不在」的假界面——正是 0.8.0 能力矩阵要防的事。

## 2. RF-Lab 的 UI 资产(到底要搬什么)

| 资产 | 现状 | 复用方式 |
|---|---|---|
| 单页 UI | `web/index.html` 15 KB + `app.css` 33 KB + `app.js` 44 KB;dist 129 KB,gzip **30,095 B** | **页面本体**:同一份,按 `caps` 显示面板 |
| 传输无关 | 同一份 JS 跑 HTTP+SSE 与 BLE WebView;TUI/手表复用行协议 | **契约**:`hasBridge` 抽象点 |
| 状态/事件模型 | `state`/`codes` 快照 + `event`/`log` 环 + `seq`;信封「只增不减」 | **直接作为 DIV 契约** |
| 能力模型 | `hello.codebook`、模块/OLED/OTA 状态 | **扩展为 `hello.caps` + `hello.tools`** |
| 交互规范 | ARM 防误触 → SEND/LONG/STOP;码库选择/编辑;事件台;遥测;键盘;`aria-live`;44px | **流程可借,实体要换** |
| 视觉 token | 琥珀/橄榄、0 圆角、面板角标、mono 数据 | **TFT 与 Web 共用**(由 CSS 生成 RGB565) |
| 单源构建 | 一份源 → 固件 gzip / APK assets / 官网 demo;`--check` + UI hash | **DIV 也接进同一构建** |
| 诚实标注 | `SIM`、路线图标签、能力矩阵 | 直接沿用 |
| OTA UX | 双槽 + token + 回滚 + BOOT 物理确认(0.7.3 规划)+ SHA-256 | DIV 有双槽,缺这套门,后置 |
| Android APP | 单 Activity + WebView + 原生 BLE 桥;BLE-only | **复用壳**:页面同源,蓝牙协议换新;DIV 版加 WiFi |
| 手表 APP | 原生 Java、自绘 View、BLE-only;LINK→PIN→CONTROL | **复用交互模式**:卡片 + 启停;不做全量 |
| TUI | `tools/rflab_tui.py`,HTTP 优先、串口回退 | 可选;DIV 可后加 |

**耦合点**:`app.js` 的领域模型是固定的——`band`(315M/433M)、8 位 hex `code`、`SEND/LONG/STOP`、
`store.max`、OLED 遥测。DIV 的实体是「CC1101 原始脉冲 profile / IR profile / 频点 / 攻击状态」,
不是固定码。**直接套会做出语义错误的界面。**

## 3. 差距:为什么不能直接复用

| 维度 | RF-Lab(C3,IDF) | ESP32-DIV V2(S3,Arduino) | 影响 |
|---|---|---|---|
| 执行模型 | 主循环 + FreeRTOS 任务;HTTP/BLE 只入队 | 功能用 `while` 独占;菜单即状态机 | 桥接必须新建「服务层」,不能包住旧功能 |
| 控制面 | 所有传输提交同一行命令 | 无命令行、无队列 | 需要 `cmd → service` |
| 状态 | 单一所有者 + 快照 + 事件环 | 全局变量散落各功能 | 需要 `state` 聚合器 |
| 射频语义 | YS 固定码模块(UART) | CC1101 原始 RX/TX + RCSwitch;NRF24 包;IR | 实体模型不同,必须能力驱动 |
| 存储 | NVS 码库 64 条 | SD 上私有二进制 + JSON;**设置也在 SD** | 码库面板要变成 profile 库;设置最好迁 NVS |
| 网络 | STA 优先 / AP 回退 + 配置页 | 只有 Captive Portal;无 STA 配置 | 控制台要自带 AP/STA 设置 |
| Flash | 1,128,400 B / 2,031,616 B(55.5%) | 1,800,912 B / 3,342,336 B(53.9%,8 MB 表) | 余 1,541,424 B;上游 4 MB 表时曾 88.7% |
| 内存 | 400 KB SRAM,无 PSRAM | 512 KB SRAM,无 PSRAM(BOM) | WiFi+BLE+HTTP+SSE+频谱要算账 |
| UI 框架 | 浏览器标准 CSS/JS | 自绘 TFT_eSPI;无设计系统 | 视觉 token 可共享,代码不能 |
| 工具模型 | 固定码库 + 少量命令 | 49 个工具、参数/动作/状态各不同 | 需要**工具描述符**统一渲染 |
| BLE 控制面 | NUS 风格 GATT + 应用层 PIN | NimBLE 用于 BLE 工具,**没有控制 GATT** | 需要新增控制服务/协议 |
| 客户端 | Android APK + 手表 APK + TUI | **无** | 复用壳/交互,换协议与页面变体 |
| 字体 | 系统字体,中文/任意 | 5×7/8×8 点阵;中文要子集字库 | TFT 中文是**有成本**的可选项 |
| 测试 | 11k+ 主机 checks + CI | 无 | 新代码必须自带 host seam |
| 工具链 | ESP-IDF / PlatformIO | Arduino IDE / core 3.x | 两套构建,CI 成本翻倍 |

**关键判断**:RF-Lab 的 UI 优势不在 HTML,而在**「一个契约,多个传输;一个状态源,多个视图」**。
全量覆盖 DIV 的最短路径不是「49 个工具各写一套页面」,也不是「读屏镜像」,而是:
**重皮 TFT(设备全量)+ 工具描述符(三端全量可达)+ 高频工具专用面板(体验)**。

## 4. 方案对比

| 方案 | 做什么 | 覆盖 49 工具 | UI 复用度 | 工作量(粗) | 主要风险 |
|---|---|---|---|---|---|
| **A. 逐工具写原生页** | 每个工具一套 Web/APP 面板 + 服务 | 需要 49 套 | 高 | 12–24 个月 | 长、易烂尾、低频工具不值得 |
| **A++. TFT 重皮 + 描述符 + 三端** | ① 49 页 TFT 重皮;② `tools[]` 描述符 + 通用面板覆盖全部;③ 高频 12 个专用面板;④ BLE + Web/Android/Watch | **①+② 全覆盖** | 高 | MVP-1 12–16 周;三端 22–28 周;全量 6–9 个月 | 通用面板体验、描述符维护 |
| **B. RF-Lab 固件移植** | IDF 固件做成 S3 + DIV board target,重写 49 工具 | 需重写 | 高(全量) | 16–24 个月 | 驱动面大、功能重写、双工具链 |
| **C. 只给 TFT 换肤** | 只套 token,不做 Web/APP | ✅(旧交互) | 低 | 1–2 周 | 不解决手机/长列表/日志 |
| **D. 维持现状** | 只用 DIV 原固件 | ✅ | 无 | 0 | 没有「结合」 |

**建议:A++。** 三层各有独立价值:
- **① TFT 重皮** 解决「设备端不好看/不好点」,并且**覆盖全部 49 个工具**;
- **② 描述符 + 通用面板** 解决「手机上每个工具都有原生入口」,不为 49 个工具各写 UI;
- **③ 专用面板 + 三端** 解决「高频工具真正好用」和「APP/手表随手控制」。

**A++ 的边界:**

| 层 | 归谁 | 说明 |
|---|---|---|
| 49 个工具的射频逻辑 | **DIV 原样保留** | 不重写算法;重皮只改绘制/输入 |
| TFT 设计系统/外壳 | 新写 | 首页/导航/状态/组件/设置 |
| 工具描述符/通用面板 | 新写 | `tools[]` + 渲染器;全量可达的保底 |
| 专用面板 | 新写 | 高频 12 个;扫描表/频谱/波形/地图 |
| 旧菜单 | **保留为 LEGACY** | 兜底/调试;不是发布门槛 |
| 发布 | **分支** `hw/esp32div` | tag `v<ver>-div.<n>`;`master` 仍是 C3,不混发 |

## 5. 目标形态

### 5.1 设备端 TFT(全量重皮)

**信息架构**

- 首页 3×3 九宫格:**WiFi / Sub-GHz / 2.4G / BLE / IR / RFID / GPS / Tools / Settings**;
  「More」层被压平,About 并入 Settings;**LEGACY 常驻页脚**,不占格。
- 首页底部:**RECENT**(最近 3 个工具)+ **SYS**(电池/SD/WiFi/BLE/堆)。
- 工具页:标题栏(分类号 + 工具名 + 状态 tag)→ 内容区 → 页脚 1–4 个 44px 按钮。
- 全局:返回/主页固定;长按 = 次要动作;确认弹层给「会发射/会擦除/会干扰」的动作。
- 搜索:键盘输入,按名称/缩写过滤工具与 profile。
- **49 个工具全部进新 UI**:先统一模板,再逐页迁移;攻击类与测量类同一套组件,不做特殊隐藏。

**布局(320×240 横屏)**

| 区 | 高度 | 内容 |
|---|---:|---|
| 状态栏 | 18 | 电池 / WiFi / BLE / SD / 时间 |
| 标题栏 | 26 | `01` + `SUB-GHZ` + 状态 tag |
| 内容 | 156 | 3 行 × 40px,或 2×2 卡片;超出用页脚翻页 |
| 页脚 | 36 | 2–3 个按钮;主按钮琥珀,危险红 |

**交互规则(针对电阻屏)**

- **不要抄手机手势**:单点、无 IRQ、共用 SPI → 用「大按钮 + 翻页 + 页脚」,不做滑动返回/惯性滚动。
- 触控目标 ≥ 40px,主按钮 ≥ 44px;按下必须有反色/描边反馈。
- 双击/误触:按下沿 + 冷却 200ms;发射/干扰类按钮二次确认。
- PCF 按键可用时映射 上/下/左/右/确认;不可用自动 touch-only(上游已有,保留)。
- 列表行:名称 + 右侧数据;选中行左侧 3px 琥珀条;不用小字号堆信息。

**视觉 token(由 `web/app.css :root` 生成 RGB565,见 §6.4)**

| token | HEX | RGB565 |
|---|---|---|
| 墨底 | `#070906` | `0x0040` |
| 基底 | `#0B0E08` | `0x0861` |
| 面板 | `#10140C` | `0x10A1` |
| 描边 | `#303823` | `0x31C4` |
| 琥珀 | `#FFB000` | `0xFD80` |
| 高亮 | `#FFD24A` | `0xFE89` |
| 骨白 | `#ECE6D4` | `0xEF3A` |
| 磷绿 | `#9BF05C` | `0x9F8B` |
| 危险 | `#FF5D50` | `0xFAEA` |

- 0 圆角、1px 描边、面板左上 16px 琥珀角标;数据一律等宽(数字/hex/RSSI)。
- 字体:标签用 8/12px 无衬线,数据用 8/12px 等宽;标题可加 16px 粗体。
  TFT_eSPI 内置字体不够;用 GFX 字体(FreeSans/FreeMono 子集)或自绘 8×12 点阵,增量 ~10–20 KB。
- **中文**:16×16 1bpp 子集 500 字 ≈16 KB,技术上可行;但覆盖不了任意 profile 名。
  **MVP 设备端只英文/拼音,中文名在 Web 显示**;要中文再单独立项(字库 + 排版 + 截断规则)。

### 5.2 Web / APP:工具描述符 + 通用面板

取消远程镜像后,Web/APP 的界面全部由**工具描述符**驱动:

**工具描述符(`hello.tools[]`)**

```json
{
  "id": "subghz.replay",
  "name": "Sub-GHz Replay",
  "cat": "subghz",
  "caps": ["subghz.rx", "subghz.tx"],
  "params": [
    {"k": "freq", "t": "enum", "v": [315, 433.92, 868], "d": 433.92},
    {"k": "profile", "t": "ref", "kind": "subghz"}
  ],
  "actions": [
    {"k": "capture", "danger": 0},
    {"k": "replay", "danger": 1, "arm": 1},
    {"k": "stop", "danger": 0}
  ],
  "status": [
    {"k": "state", "t": "enum", "v": ["idle", "capturing", "replaying"]},
    {"k": "rssi", "t": "i16"},
    {"k": "pulses", "t": "u32"}
  ],
  "stream": {"k": "log", "max": 100}
}
```

**通用渲染器**(Web/APP 共用):

- 头部:工具名 + 分类 + 状态 tag。
- 参数:enum/range/bool/text/ref → 下拉/滑杆/开关/输入/选择器。
- 动作:`ARM` → `START/STOP`;`danger=1` 二次确认;进行中显示 `RUNNING`/`STOP`。
- 状态:key-value 网格(最多 8 项),按 `status[]` 渲染。
- 流:`log` 事件台 / `table` 表格 / `spectrum` 频谱 / `map` 轨迹;
  通用渲染器只做 log/table;spectrum/map 走专用面板。
- 能力门:`caps` 不满足 → 禁用并显示原因(空舱/无硬件/传输占用)。

**专用面板(高频 12 个)**:

| 面板 | 工具 | 为什么专用 |
|---|---|---|
| `wifi.scan` | WiFi Scanner | 表格 + 排序/筛选 + 信号条 |
| `wifi.monitor` | Packet Monitor | 频谱/瀑布 |
| `subghz.replay` | Replay/Saved | 波形 + profile 选择 |
| `ble.scan` | BLE Scanner/Sniffer | 表格 + RSSI 排序 |
| `nrf.spectrum` | 2.4G Scanner | 128 信道频谱 |
| `ir` | Record/Universal | 品牌/按键两级选择 |
| `sys` | SD/Update/Log | 文件树/进度/日志 |
| 其余 | 全部工具 | 通用面板即可用 |

**覆盖率策略(写死):**

- **49 个工具全部有描述符**;没有专用面板的工具用通用面板(参数 + 启停 + 状态 + 日志)。
- 专用面板只做高频 12 个;不为了「好看」给低频工具各写一套。
- 复杂流(`spectrum`/`map`)先只在专用面板提供;通用工具显示 `PHONE ONLY` 或数值摘要。
- 所有工具都受 `caps` 门控;无硬件/被占用时禁用,不画假按钮。

**网络与射频共存(先写死)**

- 控制台网络:**STA 优先 / AP 回退**,凭据存 NVS;AP 密码是门槛,HTTP 无登录(与 RF-Lab 同边界)。
- `wifi.scan` 可在 AP/STA 下做,但扫描瞬间页面可能断连 → 先提示,失败自动重连。
- `wifi.monitor`(Packet Monitor)需要 **monitor 模式**,会关掉 AP/STA → 手机页面会断;
  此时用 BLE 控制/手表,或回到 TFT。
- Sub-GHz / NRF / IR 是独立射频,可与 WiFi 控制台共存;但同一时刻只允许一个服务持有该射频。

**传输与契约**

- `GET /api/hello`:`{fw,build,ui,proto,board,target,caps:[...],tools:[...],limits:{...}}`;
  `target="c3"|"div"`,客户端/OTA 用它区分硬件分支,不交叉升级
- `GET /api/state`:状态快照(超集,未知字段忽略)
- `GET /api/events`:SSE(`hello/state/event/log`)
- `GET /api/tools`:工具描述符完整列表
- `GET /api/profiles?kind=subghz|ir`
- `POST /api/cmd`:`{"op":"subghz.replay","params":{"freq":433.92},"arm":true}`
- `POST /api/net` / `POST /api/console`:AP/STA 凭据、控制台开关
- 约定沿用 RF-Lab:快照按 `seq` 推送;信封只增不减;失败不静默。

**页面策略:一份 `web/`,不分叉**

- `hello.caps/tools` 决定面板与工具显隐;RF-Lab(C3)显示 codebook/固定码;
  DIV 显示工具列表/通用面板/专用面板。
- 页面标题/品牌从 `hello.board` 取;不生成第二份 HTML,不维护第二套 CSS。
- 代价:页面会变大(工具列表 + 通用渲染器 ~10–15 KB gzip);RF-Lab 80 KB 预算仍够(gzip 现 30 KB)。
- **首屏零外部请求**;只有用户点 `CHECK LATEST` 才访问 Pages(0.7.3 规则不变)。

**控制台模式(独占)**

- 从 TFT「CONSOLE」或设置打开;显示 AP SSID / IP / 二维码 / 已连接客户端 / 堆。
- 控制台开着时,**旧菜单的射频功能暂停**;页面显示 `DEVICE BUSY // legacy feature`。
- 退出控制台回到旧菜单;设置可存「开机进控制台」,用于桌面实验。

### 5.3 全量覆盖 / LEGACY

- **TFT 覆盖 49 个工具**:49 页重皮,设备端全量。
- **Web/APP 覆盖 49 个工具**:每个工具有描述符;通用面板保底,高频 12 个专用面板。
- **手表覆盖子集**:状态/收藏/启停/主参数/事件;复杂工具 `PHONE ONLY`。
- **LEGACY 保留**:旧 8 格菜单原样可用,作为兜底/调试;不是「攻击类专属」。
- **攻击类不再隐藏**:TFT/浏览器/APP/文档都可以出现;页面保留「授权测试」提示。
- **公开文案单独决策**:设备 UI 全量 ≠ 官网必须宣传攻击类;官网仍可只讲实验/测量。
- 旧功能的 UI 逐步迁入新组件,但**射频行为不改**;每个迁移单独 Device 证据。

### 5.4 三端客户端(Web / Android / Watch)

**传输矩阵**

| 端 | 主传输 | 备用 | 能做什么 | 不能做什么 |
|---|---|---|---|---|
| **Web** | HTTP+SSE | — | 工具列表 + 通用面板 + 专用面板 | WiFi monitor 时会断连 |
| **Android APP** | WiFi HTTP/SSE | BLE GATT | 同一份页面;WiFi 全量面板;BLE 控制/状态 | BLE 不推频谱/大表格 |
| **Watch APP** | BLE GATT | — | 状态/收藏/启停/ARM/主参数/事件 | 全量 UI、键盘、OTA |

**交互一致性**

- 三端同一套 token/文案/状态语义:`ARM`、`START/STOP`、`RUNNING`、`DEVICE BUSY`、`CAP`。
- Web/APP 是**同一份 `web/`**;APP 只是 WebView + 传输桥,不复制 UI。
- Watch 是「遥控器」布局:大卡片、1–2 个主按钮,不用表格/长文;复杂界面提示 `PHONE ONLY`。
- **发射/干扰类**:Web/APP 先 `ARM` + 二次确认;手表**按住 800ms 启动**,松手/点 `STOP` 停止;
  不做「一键误触」。

**Android APP**

- 复用 RF-Lab 的壳:单 Activity + WebView + 原生 BLE 桥;新增 **WiFi 模式**(直接加载 `http://<ip>/`)。
- 扫描:按 DIV 的新 Service UUID 过滤;显示名称/RSSI;PIN 4 位;断线回扫描页。
- 平台:沿用 RF-Lab 的 **Android** 壳(现有 APP 是 Android);iOS 先用浏览器,另做 Swift 客户端另算。
- 打包:共享代码 + `div` flavor(建议包名 `dev.rflab.div`),v1 不影响 RF-Lab 的 APK 发布。
- 版本:APP 内页面是构建时冻结副本;`hello.ui` 与当前页面不一致时提示「刷新/更新 APP」。

**Watch APP**

- 复用 RF-Lab watch 的 BLE 客户端/PIN/重连;新增 DIV 屏幕(Java 自绘,402×476 基准)。
- 页面:**LINK → PIN → HOME**(状态 + 收藏 6 个)→ **TOOL**(启停/ARM/主参数)→ **EVENTS**(最近 10 条)。
- 工具覆盖:所有「有启停语义」的工具;需要文本/长列表的工具显示 `PHONE ONLY`。
- 平台:以 RF-Lab 的 **OPPO Watch 2 / ColorOS Watch(Android 8.1,402×476)** 为基线;
  Wear OS/RTOS 手表另算,不承诺同一份 APK。
- 不做:键盘、profile 编辑、OTA。
- 独立包(建议 `dev.rflab.div.watch`),不与 RF-Lab watch 混装;可复用其 BLE 代码。

**BLE 控制协议(设备侧)**

- **新 GATT service**(不复用 RF-Lab 的 UUID,避免混连);RX write / TX notify;JSON 行。
- `hello`(board/caps/tools/pin_required)、`auth`、`state`(5Hz 上限)、`event`、`cmd`、`log`。
- MTU 247;按 `MTU-3` 分片;`\n` 重组;5 次错误 PIN 断开并退避。
- 与 HTTP 共用同一个 `state`/`event`/`cmd` 层;BLE 只做传输,不复制业务。
- **带宽**:状态/事件可以;大表格/频谱不行(留给 WiFi)。

**共存/降级(关键)**

- WiFi monitor/attack 会关 AP → HTTP 断;此时 **BLE 控制仍可用**(若没有 BLE 工具在跑)。
- BLE jammer/spoofer 会占 BLE → 手表/APP 的 BLE 断;此时 **WiFi/TFT 可用**。
- 两者都被占(如 BLE jammer + WiFi monitor)→ 只能 TFT/按键;页面显示 `BOTH RADIOS BUSY`。
- 这不是缺陷,是单射频设备的物理边界;UI 必须显示「哪条链路可用」。

**工作量**

- 描述符 + 通用渲染器:2–3 周;BLE 控制服务+协议+auth:2–3 周;
  Android flavor:2–4 周;Watch:3–5 周。
- 三端都依赖 `caps/tools` 契约;先做 R3 的描述符,再做 R5/R6。

## 6. 架构

```text
┌──────────────────────── ESP32-S3 (DIV V2) ─────────────────────────┐
│  TFT 外壳        Web(HTTP/SSE)     Android(WiFi/BLE)   Watch(BLE)   │
│  ui_kit          工具列表/通用面板   WebView 同一页       简化遥控     │
│      │                │                   │                 │       │
│      └────────┬───────┴─────────┬─────────┴─────────────────┘       │
│               ▼                 ▼                                   │
│      state 聚合器 + 事件环      BLE GATT                             │
│               │                (JSON/PIN)                           │
│      tools registry(描述符)+ service 层(非阻塞 tick)              │
│   wifi / ble / nrf / subghz / ir / rfid / gps / sys                │
│                   │                                                 │
│   DIV 旧组件:CC1101(SmartRC)/ RF24 / IRremote / NimBLE / WiFi / SD  │
│                   │                                                 │
│   TFT_eSPI / XPT2046 / PCF8574 / IP5306 ADC / WS2812                │
└─────────────────────────────────────────────────────────────────────┘
        │
        └─ LEGACY:原 8 格菜单 + 原功能 while 循环(保留,兜底)
```

### 6.1 服务模型

- 每个服务:`begin() / tick(now) / snapshot(json) / cmd(op, args)`;`tick` 不阻塞 >10ms。
- `tools registry` 保存描述符,`hello.tools` 直接返回;参数/动作由服务校验,客户端不猜。
- 事件进环形缓冲;`state` 变化按 5Hz 上限推送;SSE 每 10s `: ping`。
- **HTTP/SSE 与 BLE GATT 共用同一个 `state/event/cmd` 层**;BLE 只做传输,不复制业务。
- 连接数:SSE 最多 2 个 + BLE 1 个;超限断开最旧,并记录 `conn_drop`。
- 射频/SPI/SD 用互斥锁;服务与旧功能**不同时持有**。
- 旧功能运行期间,控制台任务只读缓存状态,不做射频操作。

### 6.2 内存 / Flash 预算(先写死,实测再调)

| 项 | 估算 | 备注 |
|---|---:|---|
| 页面 gzip | +10–20 KB | 工具列表 + 通用渲染器;总 ~40–50 KB |
| HTTP/SSE/JSON | +35–50 KB | `WebServer` 或 IDF httpd |
| 服务层 | +30–45 KB | 8 个类目服务(骨架) |
| 描述符/注册表 | +5–10 KB | 49 个描述符(JSON/PROGMEM) |
| TFT 外壳/字体 | +20–35 KB | 组件 + GFX 字体 |
| BLE 控制面 | +10–20 KB | GATT/JSON/PIN;RAM +15–25 KB |
| **合计** | **+110–180 KB** | R2 实测(8 MB 表)已占 **1,800,912 B / 3,342,336(53.9%)**,余 **1,541,424 B**;全量 +110–180 KB 先放得下 |
| RAM | +50–85 KB | SSE 2 连接 + BLE + JSON + 频谱缓冲 |

> 取消远程镜像后少了 ~10–20 KB(读屏/RLE/输入队列)。R2 改用设备实测 8 MB 表后,
> `firmware.bin` 1,800,912 B / 3,342,336 B = **53.9%**,余 **1,541,424 B(~1505 KiB)**;
> 全量 + 三端(+110–180 KB)先放得下。2×4 MB app + 8 MB data 仍可作后续选项,
> 但不再是 R2 的硬门槛。

### 6.3 分区(R2 已对齐设备 8 MB;2×4 MB 为后续选项)

| 分区 | 偏移 | 大小 |
|---|---|---|
| nvs | 0x009000 | 20 KB |
| otadata | 0x00E000 | 8 KB |
| app0 | 0x010000 | **3264 KB** |
| app1 | 0x340000 | **3264 KB** |
| spiffs | 0x670000 | **1536 KB** |
| coredump | 0x7F0000 | 64 KB |

- 与设备 0x8000 实测表**逐项一致**;`partitions-div.csv` 已改为此表,构建前由
  `firmware-div/scripts/check_partitions.py` 校验。
- `0x800000` 之后 8 MB 仍未分配;暂不重分区,R2 无 USB 重烧/OTA 迁移风险。
- 若全量 UI + CJK + 面板缓冲超过 3.26 MB,再评估 2×4 MB app + 8 MB data;
  代价仍是 USB 重烧一次 + 旧表迁移验证,NVS 位置不变。

### 6.4 单一源

| 源 | 生成物 | 说明 |
|---|---|---|
| `web/app.css :root` | `firmware-div/src/ui_tokens.h` | `firmware-div/tools/gen_ui_tokens.py` 解析 HEX → RGB565;`--check` 防漂移 |
| `web/` 一份 | RF-Lab 固件 gzip / APK assets / 官网 demo / DIV 固件 gzip | `build_web.py` 加 `--target div` 只改输出路径,不改源 |
| 工具描述符(固件) | `hello.tools` / TFT 菜单/通用面板 | 单一注册表;不手写第二份 |
| `firmware-div/partitions.csv` | 分区表 | 与 RF-Lab 的 `firmware/partitions.csv` 分开,不混用 |
| `hardware/div/`(新) | 引脚表/文档 | 不与 C3 的 `hardware/wiring.json` 混 |

### 6.5 仓库布局(开工时)

```text
# 以下目录在分支 hw/esp32div;web/ android/ watch/ 与 master 共享
firmware-div/            # DIV 固件(Arduino/PIO),独立构建目标
  platformio.ini         # 或 arduino-cli 脚本;pin core/libs
  partitions.csv
  src/                   # 上游源码 + console/ + ui_kit/ + services/ + tools/
  scripts/
web/                     # 同一份页面源(RF-Lab + DIV 共用)
android/                 # 复用现有 APP,加 div flavor(或独立 android-div/)
watch/                   # 复用现有 watch,加 div flavor 或新包
docs/05-ref-esp32div.md  # 本文(方案/边界)
docs/evidence/           # R1+ 上机证据
.github/workflows/div.yml  # 编译 + 体积门(不阻塞 RF-Lab CI)
```

## 7. 路线与里程碑

> 以 gate 为准,不以日历为准;每步都要有证据文件,失败也写。

| 阶段 | 内容 | 退出条件(gate) | 执行 | 粗估 |
|---|---|---|---|---|
| **R1 体检** | 备份 16 MB;`flash_id`/PSRAM;分区表;I²C 扫引脚+地址;PCF 按键;触摸四角;SD;CC1101 `VERSION`;NRF24;电池 ADC;IR;WS2812;串口 boot log | 板版本/PCF 地址/引脚/Flash/PSRAM **写死**;原固件可回滚 | U | 2–3 天 |
| **R2 平台** | PIO/arduino-cli 构建上游;pin 版本;CI 编译+体积门;备份/恢复;重分区(建议) | 干净构建可复现;`div-build` 绿;原功能启动 | A+U | 1–2 周 |
| **R3 设计系统/外壳/描述符** | token/字体/组件;首页/导航/搜索/设置;`tools[]` schema/registry;49 页模板 | 所有工具可达;首页/设置重皮;`hello.tools` 可返回 49 条 | A+U | 3–4 周 |
| **R4 TFT 重皮 wave 1** | 首页 + 12 个高频工具 | 12 页视觉/交互 QA;射频行为零变化 | A+U | 3–4 周 |
| **R5 通用面板 + 核心服务** | 描述符渲染器;`subghz/sys/wifi.scan/ble.scan/nrf.spectrum/ir` 六类;专用面板 Top 6 | 手机/APP 能看/控 6 类;命令往返 <300 ms;heap 记录 | A+U | 6–8 周 |
| **R6 BLE 控制通道** | 新 GATT service + JSON 行 + PIN + `hello/state/event/cmd` | 手机/手表能连;MTU 247;5Hz state;5 次错误 PIN;与 WiFi 共存 | A+U | 2–3 周 |
| **R7 Android APP** | 复用 WebView 壳 + WiFi/BLE 双传输 + DIV flavor | 安装/扫描/PIN;WiFi 全量面板;BLE 控制/状态;页面同源 | A+U | 2–4 周 |
| **R8 手表 APP** | LINK→PIN→HOME→TOOL→EVENTS;收藏 + 启停/ARM/主参数 | 402×476 可用;BLE-only;断链先 STOP;不做全量 UI | A+U | 3–5 周 |
| **R9 TFT 重皮 wave 2** | 剩余 37 页(含攻击类/RFID/GPS/Tools) | 49 页全部重皮;视觉一致;无溢出 | A+U | 6–10 周 |
| **R10 全量描述符/专用面板** | 49 条描述符补齐;攻击类/RFID/GPS 参数与状态;OTA | 49 工具都有入口;复杂工具明确 `PHONE ONLY`/专用 | A+U | 6–10 周 |
| **R11 发布** | 文档/许可/版本/Release/回滚镜像/用户指南 | 72h 老化;OTA/回滚;NVS/SD 保留 | A+U | 1–2 周 |

**MVP-1(Web/TFT)= R1–R5(约 12–16 周)**:TFT 首页 + 12 个高频工具重皮;
Web/APP 通用面板 + 6 类核心服务;系统遥测;旧菜单不动。

**MVP-2(+Android)= R1–R7(约 18–22 周)**:同一份页面进 APP,WiFi 全量面板,BLE 控制/状态。

**MVP-3(+Watch)= R1–R8(约 22–28 周)**:手表只做状态/收藏/启停/ARM/事件。

**全量 = +R9–R10(6–9 个月)**:49 页全重皮 + 49 条描述符;低频工具用通用面板。

**并行**:R3(描述符/设计系统)与 R2(构建)可并行;R4(重皮)与 R5(服务)可并行;
R6 在 R3 契约后开始;R7/R8 在 R6 协议稳定后并行;R9/R10 与 APP/手表并行。

**分支策略(写死):**

| 项 | 规则 |
|---|---|
| 分支名 | `hw/esp32div`;从 `master` 拉出,定期 merge `master` |
| 共享代码 | `web/`、`android/`、`watch/`、`tools/`、`docs/` 以 `master` 为准;DIV 需要改 UI/契约时,**先合 `master`,再 merge 到分支**,避免两份页面/两个客户端 |
| 分支专属 | `firmware-div/`、DIV 驱动/TFT/描述符、`partitions-div.csv`、`div-build` CI |
| CI | `master` 的 host/static/firmware required checks 不变;分支额外跑 `div-build`(编译+体积) |
| 发版 | C3 继续 `v0.7.2`/`v0.7.3`/`v0.8.0`;DIV 用 `v<ver>-div.<n>`(如 `v0.8.0-div.1`),资产单独;不混发 |
| 回滚 | DIV 分支不改变 C3 的 OTA/分区;DIV 自己的双槽/分区在分支内验证 |
| 身份 | `hello.target="div"`;OTA manifest 按 target 分开;APP/手表按 `board/target` 选择协议与面板,不把 DIV 固件刷进 C3 |

## 8. 验收口径

| 层 | 口径 |
|---|---|
| **Build** | `pio run -e div`(或 arduino-cli)产物大小;app < 1,900,000 B(不重分区)或 <50% 槽(重分区);CI 绿 |
| **Host** | `node --check`;`build_web.py --check`;`gen_ui_tokens.py --check`;新增 tools schema/描述符校验/通用渲染器/state/input 单测 |
| **Device(TFT)** | 49 页可达;12 页视觉 QA;触控目标 ≥40px;无溢出;射频行为与旧固件一致;截图/相机证据 |
| **Device(Web/APP)** | 每类工具:描述符渲染/参数校验/ARM/启停/状态/日志;无硬件时禁用;console error 0;命令往返 <300 ms |
| **Device(BLE)** | 手机/手表:扫描/连接/PIN;MTU 247;5Hz state;`cmd` 回执;5 次错误 PIN;与 WiFi 共存;BLE 工具占用时显示 BUSY |
| **Android** | 安装/扫描/PIN;WiFi 全量面板;BLE 控制/状态;页面 `ui` 一致;console error 0 |
| **Watch** | LINK→PIN→HOME→TOOL→EVENTS;收藏 6;启停/ARM;断链先 STOP;402×476 可读;不做全量 UI |
| **诚实** | 未实现/无硬件的工具禁用;不把「能收到」写成「能复制固定码」;不把 BLE 控制写成「全量界面」 |

## 9. 风险与边界

1. **V2.0 硬件差异是“批次”风险,本机已按实测收口。** PCF 固定 8/9+0x20、五键 20/20、
   无 0x55、触摸/IR/WS2812 PASS、NRF 三路在位、CC1101/BLE/2.4G 已验(§1.4);
   **电池无电芯 → `unsupported`。R1 gate = GO(有条件,21:30);桥接/TFT 外壳代码待 R3 规格评审。**
2. **取消远程镜像后,Web/APP 的全量覆盖依赖描述符 + 服务,而不是像素。** 每个工具都要有
   描述符、动作和状态;**低频工具只能用通用面板**,体验不如专用面板——这是有意的取舍。
3. **描述符不是免费的。** 49 个工具的参数/动作/状态要逐个梳理;描述符写得含糊,通用面板
   就会变成「按钮很多但不知道干什么」。R3 必须先定 schema,R10 逐个补齐。
4. **阻塞式功能与服务不能共存。** 服务与旧功能**不同时占用同一总线/射频**;
   旧功能运行时页面显示 `DEVICE BUSY`;WiFi monitor 会关 AP。
5. **Flash 余量约 1.5 MB(8 MB 表),不再是 ~11%。** 当前 1,800,912 / 3,342,336 = **53.9%**,
   余 **1,541,424 B**;全量 +110–180 KB 先放得下。**2×4 MB app + 8 MB data 只在全量超
   3.26 MB 时再评估**(与 §11.3 的决定一致),不再作为 R2 硬门槛。
6. **RAM/无 PSRAM。** WiFi + BLE + HTTP + SSE + 频谱要实测;控制台模式关闭背景扫描;
   SSE 限 2 连接;heap <40 KB 时降级为 1 fps/关面板。
7. **49 页重皮的工作量。** 不做模板就会变成 49 套布局;必须先有 `ui_kit`(状态栏/标题/列表/
   卡片/页脚/弹层/进度/键盘),再逐页迁;否则一定烂尾。
8. **语义错配。** CC1101 原始 RX/TX ≠ 固定码编解码;DIV 的 profile 是私有二进制/JSON。
   UI 若沿用「码库/band/8 位 hex」,用户会以为能复制滚动码——必须换实体模型。
9. **上游漂移。** 4.4k stars、160+ open issues、无测试;fork 要 pin commit,升级要 diff;
   不要把上游「能编译」当成「能上机」。
10. **授权使用/文案。** 新 UI 全量包含攻击类;保留「仅限自有/授权设备」提示。是否把攻击类
    写进官网是文案决策;不要把「设备菜单里有」写成「官网推荐使用」。
11. **许可。** 上游 MIT;但 **RF24 = GPL-2.0**、IRremoteESP8266 = LGPL-2.1;合并二进制分发
    时必须满足 GPL(提供对应源码)或替换 RF24;RF-Lab 无 LICENSE → 默认保留所有权利。
12. **单射频三端互斥。** WiFi monitor/attack 会关 AP → HTTP 断;BLE jammer/spoofer 会占 BLE →
    手表/APP 的 BLE 断;两者都占(如 BLE jammer + WiFi monitor)只能 TFT/按键。
    UI 必须显示「哪条链路可用」,不要假装三端永远在线。
13. **手表范围必须收窄。** 402×476、BLE-only:不做全量 UI/键盘/OTA;只做状态/收藏/
    启停/主参数/最近事件。要把 49 个工具都塞进手表,既做不完也不好用。
14. **客户端版本漂移。** APP 内页面是构建时冻结副本;`hello.ui`/`proto` 不匹配时提示更新;
    BLE 协议 bump 必须「只增不减」,旧 APP/手表至少能显示状态与已知工具。

## 10. 许可与归属

- 上游 **MIT**(Copyright (c) 2023 CiferTech):允许复制/修改/分发,条件是保留版权与许可声明。
- 依赖不是一套许可:**RF24 = GPL-2.0**(Arduino Libraries 索引与源码头);**IRremoteESP8266 = LGPL-2.1**;
  TFT_eSPI/PCF8574/XPT2046 的 SPDX 需逐项核对。**只要链接 RF24,GPL-2.0 就会覆盖整个合并固件**——
  公开分发必须提供对应源码/许可,或改用无 copyleft 的 2.4G 驱动;私有自用不受影响。
- RF-Lab 当前**没有 LICENSE 文件** → 默认保留所有权利;要把 MIT/LGPL 代码并进来并对外发布,
  先定本仓库许可(或至少加 `THIRD_PARTY_NOTICES.md` 记录来源/版本/文件)。
- 不复制 KILAZ 分支的代码(其许可以上游为准,但改动来源复杂);只把它当 **V2.0 差异的事实来源**。

## 11. 待拍板(影响 R2–R10 的范围)

1. **全量覆盖确认**:新 UI 是否就按「49 个工具全进」做?**建议是**;LEGACY 只作兜底。
2. **描述符 vs 专用面板**:接受「低频工具用通用面板」(建议),还是坚持每个工具都做专用面板(12–24 个月)?
3. **是否接受一次 USB 重分区?** 已决定 R2 **先用设备实测 8 MB 表**(不做 USB 重分区;app 槽 3,264 KB,当前 54.0%);若全量 UI + CJK 超 3.26 MB,再评估 2×4 MB app + 8 MB data。
4. **许可/分发**:私有自用 / 公开(GPL-2.0 义务)/ 替换 RF24;公开前必须定。
5. **公开文案**:官网是否展示攻击类?**建议官网仍以实验/测量为主**,设备 UI 全量。
6. **首批 12 个工具**:建议 WiFi Scan/Monitor、SubGHz Replay/Saved、BLE Scan、NRF Spectrum、
   IR Record/Universal、SD/System;可按你的使用频率调整。
7. **三端范围**:Android + Watch 都做?**建议是**;Watch 先做「收藏 + 启停 + 事件」,
   不做全量 UI。
8. **打包策略**:共享 APP + `div` flavor(建议)还是独立 APP/仓库?Watch 建议独立包
   (`dev.rflab.div.watch`),避免与 RF-Lab watch 混装。
9. **BLE 边界**:新 UUID + 4 位 PIN,沿用 RF-Lab 的「应用层门,不是链路加密」;是否要 bond/配对
   由你定(会增加兼容成本)。
10. **分支名/版本号(已定)**:`hw/esp32div` + `v<ver>-div.<n>`(如 `v0.8.0-div.1`);
    `hello.target="div"`,`master` 的 `versionName` 不动。共享代码的 owner 仍是 `master`,
    不要在分支里改第二份 `web/`。

## 12. 证据与复现(本次调研做了什么)

- 上游源码(2026-12-05 抓取):`ESP32-DIV.ino` 169 KB、`Theme.cpp`、`Touchscreen.cpp`、
  `SettingsStore.cpp`、`shared.h`、`utils.cpp/h`、`config.h`、`BoardConfig.h`、`wifi.cpp`、
  `bluetooth.cpp`、`subghz.cpp`、`ir.cpp`、`rfid.cpp`、`gps.cpp`;发布说明 v1.7.2。
- 分区表:下载 `docs/firmware/ESP32-DIV-v2-v1.7.2-merged.bin`(1,808,960 B),在 `0x8000`
  逐 32B 解析,得 §1.2 的表;app = 1,808,960 − 0x10000 = **1,743,424 B**。
- V2.0 差异:KILAZ `ICBizLabs/ESP32-DIV-KILAZ` README(0x20/0x27、I²C 引脚、按键稳定性、0x55)。
- 依赖许可:GitHub API 查 `IRremoteESP8266`(LGPL-2.1)、`SmartRC-CC1101`(MIT)、
  `ArduinoJson`(MIT)、`NimBLE-Arduino`(Apache-2.0);RF24 按 Arduino Libraries 索引为 GPL-2.0。
- RF-Lab 侧:`web/` 体积、`build_web.py` 单源构建、`01-ui.md` 的契约/验收;
  本文 v4 把 DIV 定位为 **`hw/esp32div` 硬件分支**,`master` 的 C3 主线与原方案保持不变;
  `android/`(WebView + BLE 桥)与 `watch/`(原生 BLE 客户端)的现有壳/交互,作为三端复用依据;
  **未在 DIV 上验证**。
- 来源(外部):
  [cifertech/ESP32-DIV](https://github.com/cifertech/ESP32-DIV)、
  [v1.7.2 Release](https://github.com/cifertech/ESP32-DIV/releases)、
  [KILAZ V2 差异](https://github.com/ICBizLabs/ESP32-DIV-KILAZ)、
  [RF24 许可(GPL-2.0)](https://www.arduinolibraries.info/libraries/rf24)、
  [Hackster 完整指南](https://www.hackster.io/CiferTech/esp32-div-full-guide-open-source-flipper-zero-alternative-472066)。
- **本段只描述 2026-12-05 调研当日状态**(当时未编译/未烧录/未接设备);后续已编译、已上机,
  实测以 §1.4 与 `docs/evidence/2026-12-05-div-v2-bringup.md` 为准。

## 13. R1 体检清单(到机后照做,先备份再写)

> 目标:把「板版本 / Flash / PSRAM / PCF 地址与引脚 / 触摸 / SD / CC1101 / NRF / BLE」变成实值。
> 表已做完(2026-12-05 21:30,**R1 gate = GO(有条件)**);R3 可开工,**桥接/TFT 外壳代码在 R3
> 规格评审通过前不写**。

```bash
# 0) 先确认串口设备;V2 是 CP2102
ls -l /dev/ttyACM* /dev/ttyUSB* 2>/dev/null

# 1) 整片备份(16 MB;文件名带日期),并记 sha256
esptool.py --chip esp32s3 -p /dev/ttyACM0 -b 460800 read_flash 0 0x1000000 div-v2-original.bin
sha256sum div-v2-original.bin

# 2) 芯片/Flash/PSRAM/MAC
esptool.py --chip esp32s3 -p /dev/ttyACM0 flash_id
esptool.py --chip esp32s3 -p /dev/ttyACM0 read_mac

# 3) 分区表(与应用内解析交叉核对)
esptool.py --chip esp32s3 -p /dev/ttyACM0 read_flash 0x8000 0x1000 div-v2-partitions.bin

# 4) 串口 boot log(115200,复位一次)
python3 -m serial.tools.miniterm /dev/ttyACM0 115200
```

| # | 项 | 通过标准 | 记录 | 2026-12-05 状态 |
|---|---|---|---|---|
| R1-1 | 原固件可回滚 | 备份 sha256 固定;`write_flash 0` 后能启动、版本仍是原版本 | 文件/哈希/启动日志 | **PASS**:16 MB / sha256 `224577…7098` / verify OK / 恢复后 v1.9.1 启动 |
| R1-2 | Flash/PSRAM | `flash_id` = 16 MB;PSRAM 有/无与 BOM 一致 | 原始输出 | **PASS**:16 MB,PSRAM 0 |
| R1-3 | I²C | 扫 8/9 + 0/1 + 5/6 + 4/5 + 1/2 等;记录 0x20–0x27 与 0x55 | 引脚/地址表 | **PASS**:8/9 上 0x20 + **0x75(IP5306)**;**无 0x55** |
| R1-4 | PCF 按键 | 5 键各按 20 次,记录丢键/连击;不行就确认 touch-only | 计数/现象 | **PASS**:五键各 **20/20**,120 s 无丢键 |
| R1-5 | 触摸 | 四角 + 中心校准;记录 raw 范围/死区/漂移 | `settings.json` 值 | **PASS**:校准 `276,3523,217,3467,6`;角点 ±4 px;中心 10 次 ±3 px;卡上无 settings.json |
| R1-6 | SD | 挂载/读写/热插拔;记录卡型/容量/速度 | 成功/失败 | **PASS**(探针 1 MHz):14.8 GB、`cardType=3`、写读/热插拔 OK;**stock 4 MHz 挂载失败** |
| R1-7 | CC1101 | `VERSION` = 0x04/0x06/0x14;`FREQ 433.92` 回读一致;RSSI 可读 | 原始输出 | **PASS**:VERSION `0x14`,433.920 MHz,RSSI -96.5 dBm;**C3↔DIV 433M 收发闭环 PASS** |
| R1-8 | NRF24 #1/#2/#3 | 逐路 `CONFIG` 可读;记录 CE/CSN 与在位 | 三路结果 | **PASS(在位)**:三路寄存器全 OK;#1↔#2/#3 链路正常;#2 发射 4/100 待优化 |
| R1-9 | 电池 | ADC 电压 vs 万用表;充电/拔电;低电阈值 | 电压表 | **N/A(无电芯,21:30)**:拔 USB 立即断电;IP5306 0x75 可读;3.00/4.20 V 是无电池 USB 读数;`caps.battery=unsupported` |
| R1-10 | IR | 手机摄像头看 TX;RX 收到已知遥控器 | 现象 | **PASS**:RX NEC `0xFD00FF/0xFD08F7`;TX 手机相机可见 5/5 |
| R1-11 | 灯/蜂鸣 | WS2812 三色;蜂鸣器(默认未配,勿按 GPIO2 假设) | 现象 | **PASS**:红/绿/蓝/灭目视正常;蜂鸣器未配 |
| R1-12 | BLE 基线(三端前置) | NimBLE 广播/连接;MTU 247;WiFi AP 同时开仍可连;5 次错误 PIN 策略可做 | 连接/MTU/共存 | **PASS**:C3 互测 MTU **247**、5 次错 PIN 断开、AP+Ble 同时连(`192.168.4.2`,RSSI -50) |
| R1-13 | 基线 | 空闲 heap / WiFi+Ble 背景扫描 / 启动耗时 | 数值 | **PASS(基线,21:30)**:探针 ready 912 ms;空闲 heap 290,144;WiFi+Ble 共存由 C3 互测(AP beacon ~10/s 即背景扫描证据) |

证据写到 `docs/evidence/YYYY-MM-DD-div-v2-bringup.md`,模板沿用 `02-plan.md` §7 的
Build/Host/Device/Unverified 四段;**失败也写**,不要用「正常」代替数字。
