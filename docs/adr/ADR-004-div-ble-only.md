# ADR-004 · DIV 控制通道:Ble-only

状态:**接受(2026-12-12)** · 决策者:项目负责人
相关:[`../06-div-ui-contract.md`](../06-div-ui-contract.md)、[`../02-plan.md`](../02-plan.md) §5.9、[`../05-ref-esp32div.md`](../05-ref-esp32div.md)

## 1. 背景

- DIV v0.8.0-div.13 同时提供 **AP / STA / HTTP+SSE / 内置 Web 控制台 / TFT** 五条入口。
- 实测代价:
  - BLE 与 STA 共存会拖死 STA 链路,只能二选一;div.13 的折中是 **STA 模式关闭 BLE**,
    等于“有网就没有 BLE 控制”。
  - 无 PSRAM、heap 30–66 KB,HTTP 页面/服务/静态缓冲长期占 RAM;
    `/api/hello` 12 KB、`/api/tools` 18 KB,需要分块和额外缓冲。
  - NVS/SPIFFS 不可靠,STA 凭证只能落 SD;SD 卡座又偶发 `Card Failed`。
  - WiFi AP/STA、HTTP 服务、Web 资源都要维护 host test、端口/流式/页面指纹与安全边界。
- 产品判断:DIV 是 **RF-Lab 的可携带射频前端**,现场操作以 **TFT + 手机/手表** 为主;
  不需要设备自己当 Web 服务器。把控制通道收敛到一条,比维持五条更可靠。

## 2. 决策

**DIV 只保留 BLE 控制 + 板载 TFT。取消 AP、STA、HTTP/SSE 和内置 Web 服务。**

### 2.1 通道

| 通道 | 状态 |
|---|---|
| 板载 TFT | 保留,本地主界面 |
| BLE GATT(Android / Watch) | **唯一外部控制通道** |
| USB 串口 | 仅用于烧录/救援,不是产品控制面 |
| AP / STA / HTTP / SSE / Web | **删除** |

### 2.2 BLE 契约

- **设备名**:`RF-Lab-DIV`(沿用 `RF-Lab-` 前缀,现有扫描器可发现)。
- **GATT**:与 RF-Lab 客户端同一套 NUS 风格服务,128-bit UUID:
  - Service `5a3d0001-7c1f-4b8e-9a55-52464c414231`
  - RX(客户端写)`5a3d0002-7c1f-4b8e-9a55-52464c414231`
  - TX(设备 notify)`5a3d0003-7c1f-4b8e-9a55-52464c414231`
- **载荷**:继续用 DIV JSON 行协议(`hello/state/event/ack/err/tool`),**不**改成 C3 的
  码库行命令;`hello.target="div"` 用于客户端区分 C3 与 DIV。
- **分帧**:UTF-8 JSON + `\n`;输入单行 ≤512 B;输出按 `MTU-3` 分块,最后一块带 `\n`;
  客户端负责重组。要求手机端协商 MTU≥247;手表 23 B 也能工作但慢。
- **节奏**:连接后订阅 TX 再发 hello;state 1 Hz;event 走环形缓冲;`cseq` 回显。
- **鉴权**:应用层 PIN(默认 `1234`,5 次错误断开);不是配对/加密,文档不得写成硬门控。
- **能力**:工具/动作仍走 `cmd` 信封;`stop` 幂等;`danger` 仍需 `arm/confirm`。

### 2.3 客户端分工

| 客户端 | 职责 |
|---|---|
| Android | DIV target:发现/连接、工具分页、通用/专用面板、命令/状态/事件;可内嵌与设备同源的 DIV 控制台页面,通过 BLE 传输层取代 HTTP |
| Watch | 最小集:连接、状态、工具列表、开始/停止、最近事件;不做全量 49 工具 |
| TFT | 不依赖手机,保留 12 高频工具 + 通用面板 |

## 3. 后果

### 3.1 收益

- 去掉 WiFi AP/STA 与 HTTP 服务:RAM/Flash 下降,不再有 BLE+STA 共存问题,
  BLE 始终可用,控制路径只有一条,host test 和证据链更短。
- 安全面收敛:没有局域网/浏览器入口,只剩 BLE 应用层 PIN。
- 与 RF-Lab 客户端复用同一 GATT 栈和扫描/连接逻辑,不再维护 DIV 专用 HTTP 客户端。

### 3.2 代价

- **失去浏览器/LAN 控制**:现场排障只能靠 TFT、手机/手表或 USB 串口。
- **固件更新只能 USB**:不做 BLE OTA(慢且风险高);`div_flash.py` 是唯一更新路径。
- **客户端必须先改**:现有 Android/Watch 只认 C3 契约;DIV target/JSON presenter 未完成前,
  BLE-only 固件没有可用控制端。
- **大响应受 BLE 吞吐限制**:工具列表必须分页;hello 保持紧凑;state 不能塞大数组。
- **Web 控制台资产转移**:设备不再 serve `web/`;若 App 复用,页面改为 APK 内资产 + BLE shim。
- **`wifi.scan` 的射频共存**:仅扫描不连接,但 BLE 连接期间扫描会争 2.4 GHz;
  需实测,失败则默认禁用或在 BLE 连接时拒绝。

### 3.3 明确不做

- 不做 BLE + WiFi 同时在线;
- 不做设备内置 HTTP/Web/SSE;
- 不做 AP 配网、STA 凭证、SD `/divnet.txt`;
- 不把 BLE PIN 写成加密/安全启动;
- 不做 BLE OTA(至少 div.14 不做)。

## 4. 迁移清单(实施时执行)

### 4.1 固件

- 删除 `div_http.{h,cpp}`、`div_net.{h,cpp}`、`div_web_asset.h`、`wificonfig.h`;
  `ESP32-DIV.ino` 去掉 WiFi/HTTP 初始化与 STA 分支。
- `div_ble.cpp`:改 UUID/设备名;去掉 `WiFi.h` 依赖与 STA 判断;BLE 启动不再受 heap 跳过?
  保留低 heap 保护;`hello` 增加 `target`,精简字段。
- `div_rt`/`div_tools.h`:删除 HTTP 专属的 net/join/clear 行;保留 `wifi.scan` 但标记共存风险。
- `div_svc_wifi.cpp`:只保留扫描;删除 join/clear/状态上报。
- 主机测试:删除 HTTP/LAN 用例;新增 BLE 分帧/分块/鉴权/工具分页/停止幂等用例。

### 4.2 客户端

- Android:扫描同时接受 C3 与 DIV;按 `hello.target` 路由;DIV 面板复用现有控制台前端
  (APK 资产 + BLE shim),或原生面板(开放决策)。
- Watch:新增 DIV 连接/状态/工具小页;协议解析器与 Android 共用 JSON 解析规则。
- 文档:契约改 BLE-only;删除 LAN/HTTP/AP 章节;更新 README、计划、官网能力描述。

### 4.3 验收

- 固件:`pio run -e div`、host test、分区/尺寸 gate;二进制中不再有 HTTP server/Web 资产符号。
- 手机:BLE 扫描到 `RF-Lab-DIV` → 连接 → PIN → tools 分页 → 命令/停止 → state/event 连续 30 min。
- 手表:连接 → 状态 → 开始/停止 → 断线重连。
- 回归:Sub-GHz 315/433 采集/回放、IR、NRF、TFT 12 面板不变。
- 证据:`docs/evidence/YYYY-MM-DD-div-ble-only.md`。

## 5. 重访条件

- Android/Watch 无法在合理工作量内支持 DIV JSON(例如 BLE 吞吐/前端改造成本过高);
- 需要无手机现场调试且 TFT 不够用;
- 需要远程/局域网批量控制(与“可携带前端”定位冲突,应重新评估);
- 硬件改版解决 BLE+WiFi 共存与 PSRAM 后,再讨论是否恢复网络通道。
