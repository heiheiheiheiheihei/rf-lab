# 现场证据

不是日志存档,是**结论的可复核依据**。换模块/换板子后如果结论变了,先检查这里的原始数据还成不成立。

| 文件 | 采集方式 | 支撑的结论 |
|---|---|---|
| [`2026-11-14-9600-capture.log`](2026-11-14-9600-capture.log) | 固件 0.3.0 的串口桥(ESP32-S3,UART1 9600,GPIO4 RX)在 180s 内把模块输出逐帧打印 | 模块主动输出 **8 字节 `FD … DF` 帧**;一次按键连发多帧(16 字节 = 两帧);码 `5555033C` / `5555034B`,频段 `F3`(315M) |
| [`2026-11-14-9600-baud.log`](2026-11-14-9600-baud.log) | 同一固件的 `PULSE` 命令用 GPIO 边沿中断测 RX 引脚脉宽 | 最短脉宽 **104µs** ⇒ **9600 8N1**(115200 读到的是 0x00 乱码) |
| [`2026-11-15-bringup.md`](2026-11-15-bringup.md) | 新硬件首跑(ESP32-C3 + 3V3 直连),逐条命令 + 观察 + 失败与误报记录 | 学码/存码/发射/改波特率可用;`F0`≈0.85s、`F1`≈0.1s;学习遥控器学到同码 |
| [`2026-11-15-oled.md`](2026-11-15-oled.md) | 0.5.0 上机:`DISP SHOW` 40 行 ASCII + 反解文本、`MON` 时间戳抓包、目视验收 | OLED 几何正确;学码/发射/长发/停止页随事件更新;**长发 `0xFE` ~25Hz / 停止 `0xFF`**,修正 0.4.0 的"无应答"结论;两条 433M 记录未解释 |
| [`2026-11-15-ui.md`](2026-11-15-ui.md) | 0.6.0 构建/主机/上机自检(18/18)、HTTP/SSE/POST、BLE 广播、APK/TUI、截图索引 | Web/BLE/Android/TUI 的交付边界与未验证项 |
| [`2026-11-16-ui-refresh.md`](2026-11-16-ui-refresh.md) | Web 资源 refresh;`build_web` + `pio run` + `assembleDebug` + mock API 布局 | 新皮肤构建事实;截图是 mock,新皮肤**未上机** |
| [`2026-11-21-pages.md`](2026-11-21-pages.md) | 仓库转 public + GitHub Actions Pages + URL/资源 200 | 官方入口切到 GitHub Pages;设备/固件无变更 |
| [`2026-11-21-ui-unify.md`](2026-11-21-ui-unify.md) | `build_web` + `pio run` + `assembleDebug` + mock API CDP 布局/交互 | `web/` 与官网同源 token/组件;gzip 16,418B;新皮肤**未上机** |
| [`2026-11-21-site-live-demo.md`](2026-11-21-site-live-demo.md) | 官网 iframe 真 UI + 本地传输 shim;CDP 交互/网络审计 | 终端区不再放截图;21/21 交互、0 `/api`、0 外部;gzip 16,745B;**未上机**;Pages 已部署 |
| [`2026-11-21-wiring-diagram.md`](2026-11-21-wiring-diagram.md) | `gen_wiring` + `build_web` + `site_check` + `host_test` + 本地 Chromium/CDP 1440×900 / 390×844 | 表驱动抽象接线图(宽/竖/两张引脚图);代码头/文档表/SVG 同源;零外部请求;新资源**未上机** |
| [`2026-11-21-ota.md`](2026-11-21-ota.md) | 串口 `OTA` + `tools/ota.py`/curl 真机;A→B→A→final;401/500/断流 | 4MB 单 app 迁到 `otadata+双1.94MB槽`;三次 Wi-Fi OTA;错 token/坏镜像/断流不换槽;NVS 9 条码保留;**崩溃回滚未实测** |
| [`2026-11-21-send-no-ack.md`](2026-11-21-send-no-ack.md) | 真机串口(115200)+ `MON`/`INFO`/`RECOVER` 逐条命令 | `SEND` 全 WARN 的根因:模块命令方向 0 应答、`acks=0`;排除 433M/超时窗口/波特率;**GPIO3→RXD 待量** |
| [`2026-11-22-device-audit.md`](2026-11-22-device-audit.md) | 只读 `INFO`/`LIST`/`STATE` + 非射频 `MODE single`;未发 RF | 当前设备 UART 命令方向已回 `F2`(`acks` 0→1);但空口 `SEND` 未复测;设备是 `511afca+dirty`,码库 13 条(含 4 条 433M 幻码) |
| [`2026-11-22-pages-cors.log`](2026-11-22-pages-cors.log) | `curl -I` 对比 GitHub Pages 与 Release 资产的 CORS 头 | Pages 返回 `access-control-allow-origin: *`;Release 资产**没有** ACAO → 浏览器一键更新只能从 Pages 拉固件 |
| [`2026-11-15-ui-serial.log`](2026-11-15-ui-serial.log) | `tools/device_selftest.py --tx` 串口全文 | 18 项上机检查的原始输出 |
| [`ui-desktop-1440.png`](ui-desktop-1440.png) 等 | Playwright + mock API | 0.6.0 旧皮肤桌面/uConsole/手机布局;不是设备截图 |
| [`ui-2026-11-16-desktop.png`](ui-2026-11-16-desktop.png) 等 | [`tools/ui_mock_server.py`](../../tools/ui_mock_server.py) + Chromium | 2026-11-16 品牌/频谱带布局;不是设备截图;新皮肤未上机 |
| [`ui-2026-11-16b-desktop.png`](ui-2026-11-16b-desktop.png) 等 | 同上,字标改为英文连字符 `RF-LAB` | 历史展示用图;仍是 mock,新皮肤未上机 |
| [`ui-2026-11-21-desktop.png`](ui-2026-11-21-desktop.png) 等 | 同上 + CDP 固定视口 1440×900 / 1280×720 / 390×844 | 设备端 mock 对照图;官网 §03 已改用交互 demo;新皮肤未上机 |
| [`site-demo-2026-11-21-desktop.png`](site-demo-2026-11-21-desktop.png) 等 | 官网页面 + CDP:1440×1250 / 390×844 / 独立 demo 1440×900 | 官网终端区真实 UI + 本地模拟;不是设备截图 |
| [`2026-11-15-wifi.md`](2026-11-15-wifi.md) | `tools/wifi_selftest.py` 15/15 + 串口全文 | 有凭据 STA-only 启动(AP 关)→15s 超时 AP 回退;AP 内配网/`WIFI CLEAR` |
| [`2026-11-15-wifi.log`](2026-11-15-wifi.log) | 串口全文 | STA 失败、AP 回退、回退后 Web 200 的原始输出 |
| [`2026-11-15-wifi-lan.md`](2026-11-15-wifi-lan.md) | 主机 LAN ping/curl/SSE/POST + 真实 Chromium | 设备接入 `SSID-A`,DHCP `192.168.5.117`;重启后 `mode=sta ap_on=0`(AP 关) |
| [`2026-11-15-wifi-lan.log`](2026-11-15-wifi-lan.log) | 串口 + 主机命令原始输出 | 真实 LAN 200/202 与浏览器 200 |
| [`ui-lan-live.png`](ui-lan-live.png) | 真实设备 Web 页面(Chromium,1280×720) | 顶栏 `NET LAN 192.168.5.117`,设置页 `LAN MODE`;非 mock |
| [`2026-11-15-sta-base.log`](2026-11-15-sta-base.log) | `device_selftest.py --tx`(STA 模式) | 18/18;不碰已保存的 STA 凭据 |

前两条来自**旧硬件方案**(ESP32-S3 + 同一块模块)。硬件换了,但模块与抓包内容不变,所以证据继续有效。

## 近期关键证据(2026-11-22 起)

| 文件 | 支撑的结论 |
|---|---|
| [`2026-11-22-firmware-flash.md`](2026-11-22-firmware-flash.md) | 用 `flash.sh` 重烧双 OTA 布局;设备码库/Wi-Fi 保留 |
| [`2026-11-22-device-selftest.md`](2026-11-22-device-selftest.md) | 自检版本无关化;26 pass / 0 fail / 1 skip(未发 RF) |
| [`2026-11-22-codebook-protocol.md`](2026-11-22-codebook-protocol.md) | 码库身份去重、越界帧、容量 64 的真机结果 |
| [`2026-11-22-app-ble.md`](2026-11-22-app-ble.md) | 0.7.1 APK 安装/自更新、BLE `NAME/GROUP/SYM/EDIT` 写入 |
| [`2026-11-22-release-0.7.2.md`](2026-11-22-release-0.7.2.md) | v0.7.2 Release 资产、设备 OTA、`build=e0f155a` |
| [`2026-11-24-m1a-radio-hal.md`](2026-11-24-m1a-radio-hal.md) | radio HAL M1a 主机/构建通过;**真机未测** |
| [`2026-11-27-ci-required-checks.md`](2026-11-27-ci-required-checks.md) | master 推送后 CI 三检绿;required checks 配置;M1a 干净构建尺寸纠偏 |
| [`2026-12-19-div51-tool-bridges.md`](2026-12-19-div51-tool-bridges.md) | div.51:36 Flipper 协议 + subghz/BLE/NRF/WiFi 桥接;构建/Host/被动上机/门控通过;主动发射与部分简化项未验 |
| [`2026-12-19-div52-full-verification.md`](2026-12-19-div52-full-verification.md) | div.52:全套主动/被动工具对端验证 + BLE/WiFi/ARP/串口/内存缺陷修复;明确未验项 |
| [`2026-12-19-div53-ram-optimization.md`](2026-12-19-div53-ram-optimization.md) | div.53:静态 RAM 优化 A 组(OTA 行缓冲按需 + BLE s_out 2 KB);Build/Host/OTA/串口/BLE/portal 验证 |
| [`2026-12-19-div54-legacy-heap.md`](2026-12-19-div54-legacy-heap.md) | div.54:RAM 优化 B 组(LEGACY 大数组按需 heap);Build/Host/服务回归;旧画面部分回归 |
| [`2026-12-19-div55-legacy-cleanup.md`](2026-12-19-div55-legacy-cleanup.md) | div.55:B组 7 个 LEGACY 画面 alloc/free 验证 + 旧菜单退出清理修复 |
| [`2026-12-19-flipper-port-m0.md`](2026-12-19-flipper-port-m0.md) | Flipper 固件移植 M0:IDF 5.4.1 构建/分区表解析/10 主机测试;当时未上机(旧值保留) |
| [`2026-12-19-flipper-port-m1-bringup.md`](2026-12-19-flipper-port-m1-bringup.md) | Flipper 固件移植 M1:原片备份/重分区/烧录、启动到全部服务、无 PSRAM 内存裁剪、BLE 广播、SD 1 MHz 挂载、串口 SD 上传;UI/射频待验 |
| [`2026-12-19-flipper-port-m2-usb-rpc.md`](2026-12-19-flipper-port-m2-usb-rpc.md) | Flipper 移植 M2:双 USB-C(CP2102 + 原生 USJ `303a:1001`→`qflipper\n`→composite `0483:5740`);`div_rpc.py` RPC/截屏流/按键注入/存储读写/Sub-GHz Read/Infrared/NRF24 可达;动画 4 KiB 预算、BLE ~55.7 KiB 默认关、截屏流 OOM 防护;实物屏/按键/空口未验 |
| [`2026-12-19-flipper-display-fix.md`](2026-12-19-flipper-display-fix.md) | ILI9341 显示修正:横屏 swap_xy+MX+RGB → stock 竖屏 TFT_ROTATION=2(MADCTL MY\|BGR,240×320,UI 232×116 居中);修左右镜像/D-pad 方向/橙蓝反色;RPC 冒烟通过,实物目视待确认 |
| [`2026-12-19-flipper-landscape-left.md`](2026-12-19-flipper-landscape-left.md) | 用户要求横屏(天线在左):LCD 改 TFT_eSPI rotation3 = MADCTL MV\|MX\|MY\|BGR(0xE8,320×240,BGR),UI 312×156;PCF 物理位不变,`BOARD_INPUT_DPAD_ROTATE` 把 bit7/5/3/4 映射为 Left/Right/Down/Up,XPT2046 猜测旋转;RPC 冒烟通过,实物待确认 |
| [`2026-12-19-flipper-physical-confirm.md`](2026-12-19-flipper-physical-confirm.md) | 用户现场确认(固件 `114f9cef`):横屏(天线左)/屏幕方向/颜色/PCF 按键方向均正常;长按 Back/触摸/蜂鸣器/空口仍待单独确认 |
| [`2026-12-19-flipper-display-sleep.md`](2026-12-19-flipper-display-sleep.md) | 休眠全白修正:日志确认 duty=0+DISPOFF/SLPIN,原理图 R34 10R 与 Q4 并联使背光无法完全关断 → 休眠清黑 GRAM、不 SLPIN、暂停 commit/draw(固件 `c9d6a1bd`);启动/空闲日志通过 |
| [`2026-12-19-flipper-display-sleep-confirm.md`](2026-12-19-flipper-display-sleep-confirm.md) | 用户现场确认(固件 `c9d6a1bd`):30 s 空闲休眠为黑色/暗黑不再全白,按键唤醒恢复原画面;其余未验项不变 |
| [`2026-12-19-flipper-rf-c3-mutual.md`](2026-12-19-flipper-rf-c3-mutual.md) | Flipper 移植 Sub-GHz 与 C3 YS-RF34DL 互测:315/433.92 两组 Princeton 码双向通(DIV Read 解出 555503/155530/0F0F0F;C3 收 RX id=1/21/2/22);修复 RMT TX payload 非内部 RAM(固件 `0ba446d6`);频谱/Read RAW/其它协议未测 |
| [`2026-12-19-flipper-rf-c3-followup.md`](2026-12-19-flipper-rf-c3-followup.md) | Sub-GHz 补测:GUI Saved 回放(433/315→C3 id1/21)、Frequency Analyzer(433.948/314.999–315.019 MHz)、Read RAW 315 抓取保存(12,414 B/2,661 samples/12 帧 555503)并回放→C3 id=21;C3 LONG 末 bit low 拉长导致 RAW 回放变 555502(id=27);RF Spectrum 无 PSRAM 报错不可用(fb/wf 仅 SPIRAM 分配) |
| [`2026-12-19-flipper-sd-20mhz.md`](2026-12-19-flipper-sd-20mhz.md) | SD 时钟 1 MHz→20 MHz(`BOARD_SD_SPI_FREQ_KHZ 20000`):SC16G 挂载 `actual=20000 kHz`;RPC 321 KB 读 56.1→~115 KiB/s(2.08×),16 KB 读/写 ~2.3×;3/3 硬复位挂载、10/10 写读一致、20 MHz 下 Sub-GHz 回归通过(固件 `3e47e475`) |
| [`2026-12-20-flipper-p0-scope-memory.md`](2026-12-20-flipper-p0-scope-memory.md) | 2026-12-20 P0:无电池假 UI/死 wlan 入口裁剪;loader 菜单先释放 ~24 KB 再启动;启动前 OOM 预检+弹窗;BLE 禁停栈释 ~55 KB;21 应用扫测;RF Spectrum 内部 RAM 条带渲染(启动/首扫/返回菜单);NRF24 三模块 CSN 去选通后 #1 probe/频谱通过;Playlist(433+315→C3 id1/21)/Jammer/Bruteforce;修前固件 `1d03b912…f510` / 终版 `4fb52f2c…f458`(2,610,944 B) |
| [`2026-12-20-flipper-capability-matrix.md`](2026-12-20-flipper-capability-matrix.md) | 能力矩阵 P0 初稿:main 19 + system 6 + settings/示例,逐项 works/partial/no-HW/unverified 与 Device 证据;待操作者确认 |
| [`2026-12-20-flipper-readraw-433.md`](2026-12-20-flipper-readraw-433.md) | Read RAW 433.92 MHz 捕获/保存/回放:5,052 samples/7,968.5 ms,`RAW_oh_no_habar.sub` 24,611 B,C3 回放解出 `RX id=1 band=433M code=5555034B`(终版固件) |
| [`2026-12-20-flipper-p0-soak30.md`](2026-12-20-flipper-p0-soak30.md) | 首轮 30 min soak 在 1298 s 暴露 JS Runner 退出视图 UAF(`js_app_free` 先释放后摘 view)→改为先 remove_view 再释放;80 轮 JS 专项 + 终版 30 min soak(1800.4 s/201 轮/402 次启动)0 panic/OOM/ViewPort lockup,heap 启动最低 95,652 B / 停止最低 90,688 B;含 coredump 解码/Sub-GHz 复测 |
| [`2026-12-20-flipper-wlan-nopsram.md`](2026-12-20-flipper-wlan-nopsram.md) | 无 PSRAM `wlan` 裁剪(min 视图/数组堆化/表项上限/WiFi 缓冲最小化/`LOADER_MIN_WLAN 40 KiB`):`Select Wifi` 真实 STA 扫描 14 AP(含 Mark/RF-Lab-1B59);3 轮打开/扫描/退出退出堆稳定 65,632 B 无逐轮泄漏;webfs/update 参数入口可进可退;带 RPC 截屏流最低 free ~6 KB |
| [`2026-12-20-flipper-nrf24-loop.md`](2026-12-20-flipper-nrf24-loop.md) | NRF24 板载空口闭环:`app_start("nrf24","selftest")` 三模块 SPI probe 通过;#3↔#2 ch76/1Mbps/PA_MIN 双向各 20/20 包 TX_DS/RX/payload 匹配(AA+CRC 与 no-AA 均 20/20),PASS |
| [`2026-12-20-flipper-usb-host.md`](2026-12-20-flipper-usb-host.md) | USB 主机侧:USB-Storage 主机只读挂载 `/dev/sdb1`(14.8 GiB)读回标记文件一致;BadUSB `run:<path>` 自动运行 Duckyscript,`046d:c529` HID 被 `usbhid-dump` 捕获 `rflab` 按键报告;U2F 启用,`0483:5741` HID 枚举 + hidraw INIT(nonce/CID/ver/caps)与 PING(`hello`)通过 |
| [`2026-12-20-flipper-subghz-bruteforce.md`](2026-12-20-flipper-subghz-bruteforce.md) | Sub-GHz BruteForce 4.0 PT2262 24bit 433MHz 实际发射:UI 0022→0090/6561,对端 C3 收到 8 帧变化码 00000350…01000350(C3 YS 模块标 `bad frame`,仅验发射/码字步进) |
| [`2026-12-20-flipper-capability-matrix-r2.md`](2026-12-20-flipper-capability-matrix-r2.md) | 能力矩阵 round 2:bad_usb→USB HID 主机捕获、u2f/wlan 编入并验证基础路径、nrf24 新增 #2↔#3 环路、subghz BruteForce 发射、USB-Storage 主机只读;未验项更新;固件 `9296fd23…21eb`(3,007,904 B) |
| [`2026-12-20-flipper-round2-soak30.md`](2026-12-20-flipper-round2-soak30.md) | round 2 终版固件 30 min soak:1808.3 s/196 轮/392 次启动/49 次菜单检查,RPC 失败 0/短截屏 0/日志错误 0;heap 启动最低 83,032 B/停止最低 78,088 B;16 host tests OK;clean apply.sh 复验 patch/overlay 与沙箱一致 |
| [`2026-12-20-flipper-ble-c3.md`](2026-12-20-flipper-ble-c3.md) | C3 对端 BLE/WiFi 互测 + no-PSRAM BLE 内存修复(固件 `86a01555…ced4`,3,007,744 B):BLE Walk 扫到并连接 C3 GATT 3 services/MTU200;Spam Apple Popup 172 包被 C3 临时 BLE 扫描器捕获 164 条/27 device ID;Flipper BLE 串口广播 `Flipper Spark`/UUID `0x3080` 被捕获;`wlan` STA 连 C3 AP(WPA2,IP 192.168.4.2);修 OOM 崩溃(延迟视图/跳 SD UUID/64 KiB 预检)与 controller `INITED` deinit 泄漏(2 轮退出 free 82,988 B 稳定);C3 4 MiB 备份恢复 verify OK |
| [`2026-12-20-flipper-capability-matrix-r3.md`](2026-12-20-flipper-capability-matrix-r3.md) | 能力矩阵 round 3:BLE Walk/Spam/串口广播与 `wlan` STA 连接更新为已验;固件 `86a01555…ced4`(3,007,744 B);其它未验项更新 |
| [`2026-12-20-flipper-blehid-wifi-spam.md`](2026-12-20-flipper-blehid-wifi-spam.md) | round 4(固件 `b8f8dff4…09c7`,3,007,088 B):BLE HID(BadUSB BLE→C3 ESP-HID,LE SC NC 配对,15 条 HIDIN 报告;限制:RPC/bridge 活跃时配对超时,需关闭 RPC);BLE Spam 10 攻击被 C3 NimBLE 扫描器捕获;C3 WiFi 攻击:SSID Spam `Frames 1101`/149 假 SSID、定向 Deauth `frames=1942`/C3 `deauth=963 disassoc=961`、Evil Portal(192.168.4.1 DHCP/192.168.4.2、DNS hijack、GET 3,843 B、POST 捕获 `lab@test.local / ***` 并回 3,814 B、`/generate_204`→302);修 no-PSRAM Evil Portal DNS cache/RTCRAM 栈/raw-socket HTTP(DMA 堆耗尽导致 DHCP/TCP 无响应)、RPC 截屏流低堆 guard、SDUP lazy RX ring 回归;C3 4 MiB 备份恢复 verify OK |
| [`2026-12-20-flipper-capability-matrix-r4.md`](2026-12-20-flipper-capability-matrix-r4.md) | 能力矩阵 round 4:`bad_usb` 增 BLE HID、`ble_spam` 增 10 攻击空口验证、`wlan_app` 增 SSID Spam/定向 Deauth/Evil Portal;固件 `b8f8dff4…09c7`(3,007,088 B);未验项更新 |
| [`2026-12-20-flipper-round5-wip.md`](2026-12-20-flipper-round5-wip.md) | round 5 WIP 进度存档(设备仍 round4 固件;未构建新固件):BLE Walk/Auto Walk/Tracker 5 类/ARP 网络扫描/端口扫描 80 开放已验;RACE 发现 UUID 常量错、Handshake 零抓包、Smart Deauth no-PSRAM wifi_init OOM、WebFS DMA 堆失败;3 处候选修复仅入沙箱/补丁未构建;C3 备份/探针/原始日志已存档 |
| [`2026-12-26-flipper-hardware-feedback.md`](2026-12-26-flipper-hardware-feedback.md) | 板载硬件反馈 H1–H4 实现 + 真机部分验证:静态 100 ms timer 无堆/新任务、notification 让出/恢复 WS2812、4 柱 RSSI 条/dBm、Sound & Display 三设置 + 10 条中文词条;实测板载 **4 颗 WS2812 链**并改为逐像素信号条;终版 3,051,264 B `9deb7657…4af4`、host 26 tests OK;真机确认中文设置/持久化、NRF24 自检 LED+蜂鸣器、Off 静音、4 颗红灯/条状变化/环境灯回红、BLE/WiFi/Sub-GHz 截屏、Smart Deauth scan 无 OOM;无 C3,30 min soak 未跑 |

本表不追求完整;新增证据按 `YYYY-MM-DD-<topic>.md` 命名,关键结论补一行即可。

> **修正(2026-11-15,0.5.0)**:`2026-11-15-bringup.md` §6 的"长发/停止之后模块没有回任何字节"
> 已被推翻。实际是 `0xFE` 心跳(长发,~25Hz)与 `0xFF`(停止),见 `2026-11-15-oled.md` §4。

## 复现条件

- 抓包时的模块 VCC 接法**没有记录**(旧文档只写了「先按 3.3V 接」);现行方案按 3.3V,但证据本身不能证明 3.3V 已可用。
- 遥控器按键时模块 LED 短暂熄灭,串口随即输出帧。
- 日志里 `[ 27556]` 是固件启动后的毫秒时间戳,不是绝对时间。

## 失效条件(出现任一条就要重新抓)

1. 换成不同型号/批次的编解码模块。
2. 模块波特率被 `BAUD` 命令改过且没恢复 9600。
3. 帧头/帧尾或第三字节含义与规格 §5 不符。
