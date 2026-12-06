# 2026-12-06 · DIV 控制台真机浏览器验收(host 浏览器 + 串口 HTTP/SSE 隧道)

版本 **0.8.0-div.4** · commit `0a4b629` · `hello.build=0a4b629` · `hello.ui=caffb03b` ·
设备 MAC `80:45:6B:43:C1:E4`(`/dev/ttyUSB0`)。

> **先说边界**:DIV 的 AP `DIV-R1`(192.168.4.1)只能从该 AP 上的设备访问;DSH 主机只有有线网卡
> (`enp1s0 192.168.5.237`,无 Wi-Fi 网卡),**无法加入 AP**。本次用
> `firmware-div/tools/div_serial_http_proxy.py` 把主机 `http://127.0.0.1:8099/` 经串口
> 调试命令(`HTTP GET/POST`, `SSE HEX`)转发到固件自己的回环 HTTP 服务:页面用固件内嵌的
> **同一份 gzip**(49,686 B),API 全部是**真实设备响应**。
> **这证明页面/JSON/SSE 与真机一致,但没有走 Wi-Fi/TCP 路径**;手机在 AP 下访问仍未验。

## 1. 结果

| 项 | 结果 |
|---|---|
| 页面模式 | `DIV-CONSOLE`,BOARD `ESP32-DIV-V2`,PROTO 1,TOOLS 49,链接 **ONLINE** |
| 分类/工具 | 8 分类、49 条(与服务端 `hello.tools=49`、`/api/tools=49` 一致) |
| fw / build / ui | `0.8.0-div.4` / `0a4b629` / `caffb03b` |
| 设备数据 | HEAP 35K、UPTIME、SD ON 1MHZ、TARGET DIV 均来自 `/api/state` |
| `wifi.scan` | 点 SCAN → `ACCEPTED` → SSE `DONE CSEQ=1 SCAN [2531MS] // OK SCAN APS=15 CH=1`,AP 表 15 行(SSID/RSSI/CH/AUTH,按 RSSI 排序) |
| 专用面板 | WiFi AP 表、SubGHz Replay(ARM/DISARM、CAPTURE/REPLAY/STOP、freq/repeat)、nRF 等按描述符渲染 |
| ARM | 点 `ARM // DANGER ACTIONS` → `ARMED // DISARM`;随后 DISARM(**未点 REPLAY,未发射**) |
| 移动布局 | 390×844 viewport:ADMIN 区堆叠、面板单列、按钮全宽,仍 ONLINE/49 |
| 浏览器错误 | **console error = 0,Runtime exception = 0**(全新 Chrome profile 的一次完整交互 run) |

截图(均 2026-12-06,`docs/evidence/2026-12-06-div-browser/`):

| 文件 | 内容 |
|---|---|
| `01-desktop-home.png` | 1280×700 首页:ONLINE、49/49、分类与 WiFi 面板 |
| `02-desktop-wifi-scan.png` | wifi.scan DONE + 15 条 AP 表 |
| `03-desktop-arm.png` | SubGHz Replay 面板 ARM 状态(ARMED // DISARM) |
| `04-mobile-home.png` | 390×844 响应式布局 |
| `browser-result.json` | CDP 断言结果(link/tools/cats/fw/build/rowsReq/errors) |

复现:

```bash
# 1) 烧 0.8.0-div.4 后,起串口隧道(占用 /dev/ttyUSB0)
python3 firmware-div/tools/div_serial_http_proxy.py --port /dev/ttyUSB0 --listen 127.0.0.1:8099
# 2) 主机浏览器打开(或跑 headless CDP 驱动)
#    http://127.0.0.1:8099/
```

## 2. 本轮发现并修复的真机缺陷

| 缺陷 | 根因 | 修复 |
|---|---|---|
| 所有 SSE 客户端收不到 `done/err` | `sseFlushEvents()` 每次 `malloc(16384)`;空闲堆 36–40 KB 时经常失败,函数静默 `return`,事件永久丢失 | 事件环 ≤32 条,改 **8 KB** 缓冲;失败仍下个 tick 重试,并强制补 state |
| Web 的 AP/BLE/SD 表永远空 | `event.data` 只有 **192 B**,放不下 32 行;页面只从事件里收行 | 新增 `GET /api/rows?tool=`,Web 在 done/err 与打开专用面板时拉取(TFT/Web 共用服务端 getter) |
| 串口验收拿不到完整 hello | 探针 16 KB 一次性缓冲在碎片化堆上失败,回落 8 KB 截断 | 探针改为**流式解 chunk 直接写 UART**;仅回环连接放宽 chunk 写预算(真实客户端仍 50 ms) |
| SSE 隧道丢事件 | 串口每 1–2 s 重连一次设备 SSE,重连不带 `since` 会跳过间隙内事件 | 固件 `SSE HEX <secs> <since>` + proxy 用 `?since=<lastSeq>` 续传 |
| 页面需要 12.4 KB hello 才能进 DIV 模式 | 慢速串口下首包可超页面 4 s 探测超时 | 附加 `GET /api/hello?lite=1`(caps/limits,无 49 摘要);页面随后用 `/api/tools` 取全量 |

## 3. 未验证

1. **手机/平板在 `DIV-R1` AP 下访问** `http://192.168.4.1/`(Wi-Fi/TCP 路径、手机浏览器)仍未验;
   本隧道绕过该路径。
2. ARM **确认框 + 真实发射**(点 REPLAY 后的 `confirm` 与 CC1101 发射)未在浏览器里点击;
   只验证了 ARM/DISARM 状态机。
3. 真实 Wi-Fi 下的 SSE 节奏/时延、弱网重连;移动截图是桌面 Chrome 的 viewport emulation,
   不是手机渲染引擎。
4. 浏览器未测 `sys.settings`/`ir.record` 等其余专用面板的交互,只验了 WiFi/SubGHz 两个 +
   通用面板渲染。
