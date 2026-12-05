# DIV MVP-1 实现设计（R4/R5）

状态:**实现中（2026-12-05）** · 分支 `hw/esp32div` · 契约见 [`../../docs/06-div-ui-contract.md`](../../docs/06-div-ui-contract.md)
本文是**代码边界与接口**,不是第二份规格;行为/字段以 06 为准,计划只登记在 `docs/02-plan.md` §5.7。

## 0. 范围（MVP-1）

| 交付 | 内容 | 不在 MVP-1 |
|---|---|---|
| 核心 | 49 条描述符、caps/gate、`hello/state/event/cmd/ack`、事件环、`seq` 单一序列器 | BLE 控制通道（R6） |
| 传输 | 设备端 HTTP/SSE（`/api/hello`、`/api/state`、`/api/tools`、`/api/events`、`/api/sse`、`/api/cmd`）+ 内置页面 | TLS/账号/AP 配网 UI |
| 服务 | `wifi.scan`、`ble.scan`、`nrf.scanner`、`subghz.replay`、`ir.record`、`sys.settings` 六类非阻塞服务 | 干扰/攻击类自动化（仍走 LEGACY） |
| TFT | 通用描述符面板 + 6 个专用面板 + 12 个高频工具页（其余仍一键进 LEGACY） | 49 页全量重皮（R9） |
| Web | 同一份 `web/` 页面按 `hello.target="div"` 渲染工具列表/通用面板/专用面板 | Android/手表（R7/R8） |

## 1. 模块边界

```text
ui_shell.cpp ──► ui_tool.cpp ──┐
web (index.html/app.js) ──► div_http.cpp ──┼──► div_rt.cpp ──► div_services.cpp ──► div_svc_*.cpp
serial console (MVP: 只读日志) ─────────────┘         │                                  │
                                                    ▼                                  ▼
                                              div_core.cpp（纯 C++,主机可测）     上游 vendored 驱动
```

| 文件 | 负责 | 依赖 | 主机可测 |
|---|---|---|---|
| `src/div_core.h/.cpp` | 描述符表、caps/gate、cmd 解析校验、state、事件环、JSON | 无 Arduino | **是** |
| `src/div_tools.h` | 生成物:49 条完整描述符 + 静态 JSON | `tools/tools.json` | 由 Python 校验 |
| `src/div_rt.h/.cpp` | caps 快照、资源组占用、工具状态、事件发射、`divrt::tick()` | Arduino/上游 | 否 |
| `src/div_http.h/.cpp` | 极简 HTTP/SSE 服务(port 80)、内置页面 | `div_rt` | 否 |
| `src/div_services.h/.cpp` + `div_svc_*.cpp` | 六类服务 `begin/tick/dispatch/status` | `div_rt` + 上游 | 否（接口可 mock） |
| `src/ui_tool.h/.cpp` | TFT 通用面板 + 专用面板 | `ui_shell` + `div_rt` | 否 |
| `web/app.js` | `target=div` 分支:工具列表/通用渲染器/专用面板 | `div_http` | `node --check` |

**单向依赖**:`div_core` 不 include Arduino;`div_rt` 不 include `div_http`;服务不直接发 HTTP。

## 2. 运行模型

- `divrt::begin()`:启动 AP(`DIV-R1`,192.168.4.1)、HTTP 80、六类服务、装载 caps。
- `loop()` 在 `shellActive()` 时每圈调用 `divrt::tick()`(≤10 ms);服务 tick 必须非阻塞。
- `cmd` 流程:`div_http`/`ui_tool` → `divcore::parseCmd` → `divcore::validateCmd` → `divsvc::dispatch` → `ack`(受理) → 服务异步完成 → `divrt::emitEvent(kind=done|err)`。
- **LEGACY 运行期间**:`divrt::busyOwner="legacy"`,所有 cmd 回 `BUSY`;服务不 tick。页面显示 `DEVICE BUSY`。
- 发射/干扰类动作必须 `arm=1 ∧ confirm=<action>`(设备只校验字段,不宣称安全)。

## 3. 资源与 caps

- 资源组:`radio`(wifi/ble 监听)、`spi`(cc1101/nrf24/sd)、`ir`(ir/nrf24#3)。
- 服务进入时 `divrt::acquire(group)`;拿不到 → `BUSY` + `busy_group`;退出/异常时释放。
- caps 以 R1 实测为基线(`docs/evidence/2026-12-05-div-v2-bringup.md`):
  `display/touch/pcf/i2c/ir/led/cc1101/nrf24/wifi/ble/http/sse/serial` 恒在;`sd` 跟随挂载;
  `battery/gps/rfid` 恒缺(`gate=cap_missing`)。

## 4. 12 个高频工具（R4）

`wifi.scan`、`ble.scan`、`ble.sniffer`、`nrf.scanner`、`nrf.esb_sniff`、`subghz.replay`、
`subghz.saved`、`subghz.jam_detect`、`ir.record`、`ir.universal`、`sys.settings`、`tools.sd_manager`。

专用面板(6):`wifi.scan`(AP 表)、`ble.scan`(设备表)、`nrf.scanner`(频谱条)、
`subghz.replay`(脉冲摘要+收发)、`ir.record`(最近码)、`sys.settings`(亮度/主题)。
其余 42 个工具:通用面板只读镜像 + `OPEN LEGACY`(T8 前不改射频行为)。

## 5. 验收

Build:`pio run -e div` + `check_size.py` ≤70%;Host:`firmware-div/tools/div_host_test.sh`
(schema V1–V12、cmd 校验、事件环、49 条渲染遍历)+ 现有 Python 门;Device:AP/curl/SSE/cmd
往返 <300 ms、12 页可达、heap 记录;Web:Chromium 加载 `/` 无 console error。
未验证项(APP/手表/攻击类效果/TFT 视觉)写 evidence,不写成已实现。
