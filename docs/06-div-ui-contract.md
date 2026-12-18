# 06 · DIV UI 契约(R3)

状态:**v2.0(2026-12-12)BLE-only;实现 0.8.0-div.16** · 适用分支 `hw/esp32div` · 目标 `hello.target="div"`

> **v2.0 变更(ADR-004)**:取消 AP/STA、HTTP/SSE 与设备内置 Web。外部控制只剩 **BLE**;
> TFT 仍是本地主界面。§3.11 的 HTTP/SSE 列与 `transport.http/sse`、`net.*` 的 AP/STA 语义
> 均为 **div.13 历史**,新客户端不得依赖。
范围:**只写规格,不含实现**。桥接/TFT 外壳/服务代码在本文评审通过前不写(evidence §1.14/§1.15)。
上位文档:[`05-ref-esp32div.md`](05-ref-esp32div.md)(方案与路线)、[`00-mvp.md`](00-mvp.md)(射频)、
[`01-ui.md`](01-ui.md)(C3 的 UI/协议/安全口径)。**冲突时**:射频行为以 00 为准、C3 既有契约以 01 为准、
本文只定义 **DIV 增量**(caps/tools/DIV 消息);计划与测试债务仍只登记在 [`02-plan.md`](02-plan.md) §5.7。

## 0. 结论(先看)

1. **DIV 是 `hw/esp32div` 分支,不是第二个产品**:`hello.target="div"`、`board="esp32-div-v2"`;
   `web/` 页面以 `master` 为唯一源,DIV 分支**不复制页面、不维护第二套 CSS/JS**。
2. **不做远程镜像**:不读屏、不注入触摸/按键。手机/手表是**按描述符原生重排**的面板,不是 320×240 放大版。
3. **能力按 2026-12-05 实测写死**:`nrf24` 三路在位但 **#2 发射弱**;`battery=unsupported`(无电芯);
   `sd=1 MHz 挂载`;`cc1101` 433.92 MHz 收发闭环 PASS;`gps`/`rfid` **不在位**;
   **NRF #3 ↔ IR(14/21)互斥;GPS 引脚未实测(文档写 47/48,源码 V2 默认 5/6),暂不写死 NRF #2 冲突**。
4. **五类消息 + 查询消息**是唯一契约:`hello/state/event/cmd/ack`(+ `get/tools`),
   **同一份 JSON、同一个 `seq` 序列**,传输只有 **BLE**(v2.0)。
5. **49 条描述符全在,但不是 49 条全可用**:缺硬件的工具仍然返回(计数恒 49),由 `caps` 判
   `cap_missing` 并禁用,**不隐藏、不画假按钮**;无专用面板的工具一律走通用面板。
6. **版本 `v<ver>-div.<n>`**(如 `v0.8.0-div.14`),`proto` 只增不减;PIN 是应用层门、
   ARM 只是防误触、固件更新只走 USB —— 不写成"加密/鉴权/硬门控"。
7. **现状:BLE-only + TFT(0.8.0-div.16,2026-12-13 手机 BLE 上机验收 + §3.7.1 `rows` 表格)。**
   已实现:49 条描述符(`tools.json` → `div_tools.h`)、`hello/state/event/cmd/ack`、
   TFT 通用面板 + 6 个专用面板、ARM/confirm、STOP 幂等、资源组 BUSY、
   SD/IR/CC1101/nRF24/WiFi-scan/BLE 服务、BLE 控制通道、315/433 MHz 子 GHz 闭环。
   **v2.0 删除**:AP/STA、`/api/*`、SSE、设备内置 Web、STA 凭证、`/divnet.txt`。
   **仍未桥接/范围外**:14 个 LEGACY(`ble.ducky`、`rfid.*` 8、`gps.*` 2、
   `tools.serial`/`tools.firmware_update`/`tools.touch_calib` 3;详见 `docs/02-plan.md`
   §5.9.6)。它们由 TFT 一键 `OPEN LEGACY` 进旧菜单;Android/Watch 的 DIV target(客户端迁移中)。
   证据见 [`evidence/2026-12-06-div-mvp1.md`](evidence/2026-12-06-div-mvp1.md)
   与 [`evidence/2026-12-12-div-ble-only.md`](evidence/2026-12-12-div-ble-only.md)。

## 1. 定位与边界

### 1.1 是什么 / 不是什么

| | 是 | 不是 |
|---|---|---|
| 仓库 | `hw/esp32div` 分支,共享 `web/`+`android/`+`watch/`+`tools/`+`docs/` | 独立仓库、独立产品、C3 主线的替代品 |
| 硬件 | ESP32-S3(16 MB Flash、**无 PSRAM**)+ TFT/touch/PCF/CC1101/3×NRF24/IR/SD | 带 PSRAM 的 S3 模组、多射频并行设备 |
| UI | 同一套 token/组件,按 `caps`+`tools` 原生重排(TFT/Web/APP/Watch) | 远程投屏、像素级复刻、手机放大 TFT |
| 协议 | C3 信封(`t/v/seq`,字段只增不减)的 DIV 扩展 | 第二套 BLE 协议、第二套 HTTP API 风格 |
| 发布 | tag `v<ver>-div.<n>`、资产分开、`target` 区分 | 与 C3 共 tag、共 manifest、交叉升级 |
| 功能 | 49 个工具全量(含攻击类),LEGACY 旧菜单兜底 | 隐藏攻击类、按地区/账号做功能门控 |

### 1.2 分支与共享代码所有权

| 资产 | 所有者 | DIV 分支能做什么 |
|---|---|---|
| `web/index.html`、`app.css`、`app.js`、`web/dist/` | **`master`** | 只消费;需要改 UI 先合 `master` 再 merge 进分支;**禁止**在分支复制一份页面 |
| `android/`、`watch/` | **`master`** | v2.0 增加 DIV 入口;手机用独立 `div-console.html`,不改 C3 主壳交互语义 |
| `tools/build_web.py` | **`master`** | v2.0 已移除 `--target div`(设备不再内嵌页面);不新增第二套页面源 |
| `firmware-div/tools/gen_ui_tokens.py` | 本分支 | DIV 专用 token 导出;合 master 时再上移 |
| `firmware-div/`、`partitions-div.csv`、`div-build` CI | `hw/esp32div` | 全部本分支专属 |
| `docs/05`、`docs/06`(本文)、`docs/evidence/2026-12-05-*` | 本文档 + 分支 | 只在本分支演进;契约变更须先改本文再改代码 |
| `docs/00`、`docs/01`、`docs/02`、`docs/03`、`hardware/wiring.json` | **`master`** | 只读;DIV 规则只写进 05/06,不开第二份规则 |

**单一源校验**:`python3 tools/build_web.py --check` 必须能证明 DIV 页面与 `master` 同源(同 hash 输入、
不同输出路径)。页面 hash 进 `hello.ui`。

### 1.3 不做远程镜像 / 读屏 / 输入注入(写死)

| 明确不做 | 原因(见 05 §0 第 3 条) |
|---|---|
| 读 ILI9341 GRAM(0x2E)推给浏览器 | `1–2 fps`;与 SPI/触摸长期争用;手机上是 320×240 放大版 |
| 注入触摸/按键事件 | 需要第二套输入仲裁,误触风险高;ARM/STOP 语义会被绕过 |
| "手机当 TFT 用"的镜像页 | 不是 RF-Lab 的原生交互;维护成本高、体验上限低 |

替代:**工具描述符 → 通用面板/专用面板**(§4、§5)。任何 PR 里出现读屏 API、镜像帧格式、
输入注入命令,直接违反本节。

### 1.4 授权边界(攻击类)

- 攻击/发射类工具**不隐藏**;但每个 `danger=1` 动作的确认框、以及该工具页脚,必须显示
  `AUTHORIZED DEVICES ONLY`(英文,与设备端一致);事件日志保留 `authorized` 提示行。
- **不做**:地理围栏、账号绑定、"合规模式"开关、按地区隐藏工具。这些都会制造"看起来合规"的假门控。
- 官网文案另算(05 §11.5):设备 UI 全量 ≠ 官网必须宣传攻击类;本文只约束设备/客户端 UI。

### 1.5 与其他文档的接口

| 本文定义 | 复用的既有规则 |
|---|---|
| `hello/state/event/cmd/ack` 的字段与语义 | `01-ui.md` §3.2/§3.3(信封、`seq`、只增不减)、§4(BLE 行协议) |
| `caps`/`tools`/`limits` | `05` §5.2 示例(**本文收紧,冲突以本文为准**)、§6.1 服务模型 |
| OTA 的 `target` 分离 | `01-ui.md` §3.4/§3.4.1(物理确认 + token)、`00-mvp` 硬约束 |
| R3 验收 | `05` §7(R3 行)、§8(验收口径) |
| 未完成项登记 | `02-plan.md` §5.7(本文不建第二份计划) |

## 2. caps 矩阵(2026-12-05 实测写死)

### 2.1 写作规则

1. **只写实测值**:来源 `docs/evidence/2026-12-05-div-v2-bringup.md` §1.10/§1.13/**§1.14/§1.15**;
   没有实测的字段写 `present:0` + `verified:0` + `reason`,**不填猜测值**(memory 规则:不把猜测写进 05 §1.4/§1.5)。
2. **`caps.list` 是唯一门控输入**:只列**在位且可用**的 cap id;缺失的能力(本机 `battery`/`gps`/`rfid`)
   **不进 list**,由 `caps.<name>.present=0` 解释原因。
3. **数值带单位后缀**(`_b` 字节、`_hz` 赫兹、`_ms` 毫秒、`_dbm` dBm、`_px` 像素);无单位用裸名。
4. **`verified`** = 有上机证据;`verified:0` 的能力不得点亮 UI,也不得被工具当成可用。
5. `caps` 是**快照**,不是配置:`measured` 记日期;数值变化必须写新 evidence 再改本节(证据只增不改)。

### 2.2 `hello.caps` 完整示例(本机 V2.0 实测)

```json
{
  "ver": 1,
  "measured": "2026-12-05",
  "list": ["display","touch","pcf","i2c","sd","ir","led","cc1101","nrf24","wifi","ble","http","sse","serial"],
  "target": "div",
  "board": {
    "id": "esp32-div-v2",
    "mcu": "esp32-s3",
    "flash_mb": 16,
    "psram_b": 0,
    "mac": "80:45:6B:43:C1:E4"
  },
  "display": {
    "driver": "ili9341",
    "w": 240,
    "h": 320,
    "orientation": "portrait",
    "bpp": 16,
    "bus": "hspi",
    "spi_hz": 27000000,
    "bl_gpio": 7
  },
  "touch": {
    "driver": "xpt2046",
    "cs": 18,
    "bus": "hspi",
    "multi": 0,
    "irq": 0,
    "cal": [276, 3523, 217, 3467, 6],
    "cal_src": "evidence-2026-12-05-1.10",
    "err_px": 4,
    "drift_px": 3,
    "raw": [150, 3839, 248, 3629]
  },
  "pcf": {
    "addr": "0x20",
    "sda": 8,
    "scl": 9,
    "keys": ["LEFT","RIGHT","DOWN","SELECT","UP"],
    "mask": {"idle":"0xFF","LEFT":"0xF7","RIGHT":"0xEF","DOWN":"0xDF","SELECT":"0xBF","UP":"0x7F"},
    "active_low": 1,
    "verified_presses": 20
  },
  "i2c": {
    "sda": 8,
    "scl": 9,
    "present": ["0x20:pcf8574","0x75:ip5306"],
    "absent": ["0x55"]
  },
  "sd": {
    "present": 1,
    "cs": 10,
    "cd": 38,
    "mount_hz": 1000000,
    "ok_hz": [1000000],
    "fail_hz": [4000000],
    "card_type": 3,
    "card_b": 15931539456,
    "hotplug": 1
  },
  "battery": {
    "present": 0,
    "verified": 0,
    "state": "unsupported",
    "reason": "no-cell",
    "source": "ip5306@0x75",
    "voltage_v": null,
    "ui": 0
  },
  "ir": {
    "present": 1,
    "verified": 1,
    "rx": 21,
    "tx": 14,
    "rx_protocols": ["NEC"],
    "tx_verified": 1
  },
  "led": {
    "present": 1,
    "ws2812_gpio": 1,
    "rgb_verified": 1,
    "backlight_gpio": 7,
    "backlight_pwm": 1
  },
  "cc1101": {
    "present": 1,
    "verified": 1,
    "cs": 5,
    "gdo0": 6,
    "gdo2": 3,
    "bus": "hspi",
    "version": "0x14",
    "freqs_hz": [315000000, 433920000],
    "tx_verified": 1,
    "rx_verified": 1,
    "rx_rssi_dbm": -96.5
  },
  "nrf24": [
    {"id": 1, "ce": 15, "csn": 4,  "present": 1, "verified": 1, "tx": "ok",   "rx": "ok", "tx_ok": 100, "tx_tries": 100},
    {"id": 2, "ce": 47, "csn": 48, "present": 1, "verified": 1, "tx": "weak", "rx": "ok", "tx_ok": 4,   "tx_tries": 100},
    {"id": 3, "ce": 14, "csn": 21, "present": 1, "verified": 1, "tx": "ok",   "rx": "ok", "tx_ok": 100, "tx_tries": 100}
  ],
  "gps": {
    "present": 0,
    "verified": 0,
    "pins": "unverified",
    "rx": null,
    "tx": null,
    "reason": "no-module-evidence; docs say 47/48, source V2 default 5/6"
  },
  "rfid": {
    "present": 0,
    "verified": 0,
    "reason": "not-in-official-shield"
  },
  "heap": {
    "at": "boot-idle",
    "free_b": 290144,
    "min_b": 284264,
    "max_block_b": 253940,
    "ble_conn_free_b": 203296,
    "boot_ms": 912
  },
  "psram": {"present": 0, "size_b": 0},
  "transport": {
    "ble":   {"present": 1, "max_conn": 1, "mtu": 247, "pin": 1, "name": "RF-Lab-DIV"},
    "serial":{"present": 1, "baud": 115200, "role": "recovery"}
  },
  "excl": {
    "spi":      ["cc1101","nrf24","sd"],
    "ir":       ["ir","nrf24#3"],
    "gps":      ["gps","nrf24#2?"],
    "radio":    ["wifi","ble"]
  }
}
```

> `ble_conn_free_b` 来自 05 §1.4(C3 连接时 heap 203,296);`heap` 只是**启动基线**,
> 不是运行保证。`nrf24[1].tx_ok=4/100` 就是"#2 发射弱"的原始口径(evidence §1.13)。

### 2.3 字段表

| cap | 类型 | 允许值/约束 | 本机实测值 | 证据 |
|---|---|---|---|---|
| `ver` | u8 | `1` | `1` | 本文 |
| `measured` | text | `YYYY-MM-DD` | `2026-12-05` | §1.14/§1.15 |
| `list` | array\<cap\> | ⊆ 注册表;唯一 | 14 项(见上) | §1.10/§1.13/§1.14 |
| `target` | enum | `div` | `div` | 05 §7 分支策略 |
| `board.id` | enum | `esp32-div-v2` / `esp32-div-v1` / `esp32-c3` | `esp32-div-v2` | §1.4 |
| `board.flash_mb` | u8 | 4/8/16 | `16` | §3.1.2 |
| `board.psram_b` | u32 | `0`=无 PSRAM | `0` | §3.1.2 |
| `display.w/h` | u16 | 原生面板尺寸 | `240`/`320` | §1.10 触摸映射(240×320 竖屏) |
| `display.orientation` | enum | `portrait`/`landscape` | `portrait` | 见 D1 |
| `display.bl_gpio` | i8 | 0–48 | `7` | 05 §1.1 |
| `touch.cal` | array\<i16\>×5 | TFT_eSPI 四点校准 + 旋转位 | `[276,3523,217,3467,6]` | §1.10 |
| `touch.err_px` | u8 | 角点误差上限 | `4` | §1.10 |
| `touch.drift_px` | u8 | 中心重复精度 | `3` | §1.11 |
| `pcf.addr` | text | `0x20`–`0x27` | `0x20` | §1.10 |
| `pcf.keys` | array\<text\> | 五键固定顺序 | LEFT/RIGHT/DOWN/SELECT/UP | §1.10 |
| `pcf.mask` | object | 空闲 `0xFF`,按下清一位 | 见示例 | §1.10 |
| `i2c.present` | array\<text\> | `地址:器件` | `0x20:pcf8574`、`0x75:ip5306` | §1.4/§3.1.3 |
| `sd.mount_hz` | u32 | 实际挂载频率 | `1000000` | §1.12 |
| `sd.fail_hz` | array\<u32\> | 实测失败频率 | `[4000000]` | §1.10 |
| `battery.state` | enum | `ok`/`unsupported` | `unsupported` | **§1.14/§1.15** |
| `battery.ui` | 0/1 | 是否允许电量 UI | `0` | §1.14 |
| `ir.rx/tx` | i8 | GPIO | 21/14 | §1.10 |
| `led.ws2812_gpio` | i8 | GPIO | `1` | §1.10 |
| `cc1101.version` | text | 寄存器回读 | `0x14` | §1.4/§3.1.4 |
| `cc1101.freqs_hz` | array\<u32\> | **只列实测可用** | `[315000000, 433920000]` | §3.1.11 |
| `nrf24[]` | array\<obj\>×3 | `id` 1–3;`tx`∈`ok`/`weak`;`tx_ok/tx_tries` | 见示例 | §1.13 |
| `gps.present` | 0/1 | 无模块证据 → `0` | `0` | 05 §1.5 |
| `rfid.present` | 0/1 | 官方 shield 未列 PN532 → `0` | `0` | 05 §1.1 |
| `heap.*_b` | u32 | 字节 | 见示例 | §1.11/§1.4 |
| `transport.*.max_conn` | u8 | SSE 2 / BLE 1 | 见示例 | 05 §6.1 |
| `excl` | object | cap → 资源组 | 见示例 | 05 §1.5 |

### 2.4 互斥矩阵(硬输入,不是软件缺陷)

| 资源组 | 引脚/总线 | 成员 | 规则 |
|---|---|---|---|
| `spi` | HSPI:SCK36/MOSI35/MISO37 | `cc1101`(CS5)、`nrf24`(3 组 CSN)、`sd`(CS10) | 同一时刻只允许一个服务持有;SD 首挂 1 MHz |
| `ir` | GPIO14(TX)/GPIO21(RX) | `ir`、`nrf24#3`(CE14/CSN21) | **IR 与 NRF#3 不能同时用**;NRF 频谱若涉及 #3,必须同时持有 `ir` |
| `gps` | 未实测:文档 47/48,源码 V2 默认 5/6 | `gps`、`nrf24#2`(仅当实测 47/48 时冲突) | 本机 `gps.present=0`;先写"引脚未定",上机后再定冲突 |
| `radio` | 2.4G 射频 | `wifi`、`ble` | WiFi monitor/攻击会关 AP;BLE 干扰/伪装会断 BLE 控制面 |

派生规则:

1. 工具声明 `caps` → 注册表映射到资源组;拿不到组 → `ack.code=7 BUSY` + `busy_group`。
2. `state.rf.groups` 实时反映已持有组,UI 必须显示"哪条链路可用"(05 §9 第 12 条)。
3. `nrf24[1].tx="weak"` 是**能力等级**,不是错误:`tx=weak` 的射频不得作为发射类工具的默认通道;
   发射类工具默认 `#1` 或 `#3`,接收/频谱可三路全用。

## 3. hello / state / event / cmd / ack 契约

### 3.1 信封总则(传输无关)

| 规则 | 内容 |
|---|---|
| 编码 | UTF-8、无 BOM、单行 JSON(SSE 内为 `data: <json>`) |
| 字段命名 | `snake_case`、ASCII;值优先整数(`0/1` 表布尔,与 `01-ui` §3.3 一致) |
| 公共字段 | `t`(类型)、`v`(信封版本=`1`)、`seq`(设备侧单调递增 u32,回绕不算错误) |
| `seq` 来源 | **单一序列器**:HTTP/SSE/BLE 共享同一 `seq`;同一状态不会被编号两次 |
| 兼容 | 未知字段/未知 `t`/未知枚举值 → **忽略**,不报错;字段只增不减(`01-ui` §3.2) |
| 完整性 | 信封必须闭合 `}`;数组字段必须完整(`items:[...]`),不得分片拼信封 |
| 大小 | SSE 单帧 ≤ 2048 B;BLE 单行 ≤ 512 B(`limits.line_max`);超限走 `get` 分页 |
| 校验 | 不合法 JSON / 缺必填 → `ack.code=1`;不静默丢弃 |

### 3.2 `hello`

BLE:订阅 TX 后首行(v2.0 唯一传输;div.13 的 HTTP/SSE 已删除)。

```json
{
  "t": "hello",
  "v": 1,
  "seq": 1,
  "fw": "0.8.0-div.1",
  "build": "a758a5e",
  "ui": "9f1c2ab0",
  "proto": 1,
  "target": "div",
  "board": "esp32-div-v2",
  "caps": {"ver": 1, "measured": "2026-12-05", "list": ["display","touch","pcf","cc1101","nrf24","ir","sd"]},
  "tools_meta": {"n": 49, "ver": 1, "hash": "8be1c0d4"},
  "tools": [
    {"id": "subghz.replay", "name": "Sub-GHz Replay", "cat": "subghz", "caps": ["cc1101"],
     "actions": [{"k":"capture","danger":0,"arm":0,"confirm":0},{"k":"replay","danger":1,"arm":1,"confirm":1},{"k":"stop","danger":0,"arm":0,"confirm":0}],
     "gate": "ok"}
  ],
  "limits": {"state_hz":5,"event_ring":32,"cmd_ack_ms":300,"line_max":512,"arm_ttl_ms":60000},
  "pin_required": 1,
  "auth": 0
}
```

| 字段 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `fw` | text | 是 | `v<ver>-div.<n>` 的 `<ver>` 部分,例 `0.8.0-div.1`(§6.1) |
| `build` | text | 是 | git 短哈希,`+` 后缀 = dirty |
| `ui` | text | 是 | 页面构建号(`build_web.py` 输入 hash);与客户端冻结页面不一致时提示刷新 |
| `proto` | u16 | 是 | 信封/消息语义版本;R3 与 C3 同为 `1`,只在破坏性变更时 +1 |
| `target` | enum | 是 | `div` / `c3`;**客户端/OTA 靠它区分硬件分支,禁止交叉升级** |
| `board` | enum | 是 | `esp32-div-v2` / `esp32-c3` / … |
| `caps` | object | 是 | §2;**对象,含 `list`**——与 05 §5.2 的 `caps:[...]` 字面不同,见 D2 |
| `tools_meta` | object | 是 | `n`=工具数(恒 49)、`ver`=描述符 schema 版本、`hash`=描述符集合 hash;`?lite=1` 时仍带本字段、**省略 `tools[]`** |
| `tools[]` | array | HTTP 是,BLE 否 | **摘要**:`id/name/cat/caps/actions/danger/phone_only/legacy/gate`(`danger` 为 v1.1 增量,= 工具最高动作危险级);完整参数见 §3.7 `tools` |
| `limits` | object | 是 | §3.10 |
| `pin_required` | 0/1 | 是 | BLE 是否需要 PIN(HTTP 无登录,此字段对 HTTP 无意义) |
| `auth` | 0/1 | 是 | 当前连接是否已鉴权;HTTP 恒 `0` 且不参与判定 |

示例只列 1 条 `tools`、`caps.list` 也只列部分;**实际 `tools` 恒为 49 条**(§5),
完整 `caps` 见 §2.2。BLE 的 `hello` **省略 `tools` 数组**,只给 `tools_meta`,
由客户端用 `get` 分页取(§3.7)。

### 3.3 `state`

BLE:一行通知(默认 1 Hz)。

```json
{
  "t": "state",
  "v": 1,
  "seq": 12,
  "data": {
    "uptime_ms": 123456,
    "target": "div",
    "board": "esp32-div-v2",
    "net": {"mode":"off","ap_on":0,"has_creds":0,"ap_ssid":"","ap_ip":"","sta_connected":0,"sta_ip":"","rssi":0},
    "ble": {"on":1,"conn":0,"name":"RF-Lab-DIV","pin_set":1},
    "sys": {"heap_free_b":290144,"heap_min_b":284264,"heap_max_block_b":253940,"psram_b":0,"sd_mounted":1,"sd_mount_hz":1000000,"boot_ms":912},
    "rf":  {"groups":[],"busy":0,"owner":""},
    "tool":{"id":"","state":"idle","armed":0,"progress":0,"elapsed_ms":0},
    "counters": {"event_drop":0,"conn_drop":0,"cmd_reject":0},
    "last":{"kind":"","tool":"","ms":0}
  }
}
```

| 字段 | 类型 | 说明 |
|---|---|---|
| `net.mode` | enum | `ap`/`sta`/`apsta`/`off`(STA 优先、AP 回退,与 `01-ui` §3.1 一致) |
| `net.rssi` | i16 | STA 未连时 `0` |
| `sys.heap_*` | u32 | 实时堆;**`heap_free_b < limits.heap_floor_b` 时客户端降级**(见 §3.10) |
| `sys.sd_mount_hz` | u32 | `0` = 未挂载;UI 必须显示 `SD @1MHz` 而不是"卡坏" |
| `rf.groups` | array\<text\> | 已持有资源组(§2.4);非空即 `busy=1` |
| `rf.owner` | text | 持有者(`tool id` 或 `legacy`) |
| `tool.state` | enum | `idle`/`running`/`arming`/`stopping`/`error` |
| `counters.event_drop` | u32 | 事件环溢出丢弃数;`>0` 说明客户端可能漏事件 |
| `last.kind`/`last.tool`/`last.ms` | text/text/u32 | 最近一条事件摘要;无事件时 `kind=""` |

**推送节奏**:状态变化才推;**上限 5 Hz**(`limits.state_hz`);空闲时 **1 Hz 心跳**。
`state` 是**超集快照**(未知字段忽略),客户端不得依赖字段顺序。

### 3.4 `event` 与事件环

```json
{
  "t": "event",
  "v": 1,
  "seq": 23,
  "kind": "done",
  "cseq": 17,
  "tool": "subghz.replay",
  "action": "capture",
  "ok": 1,
  "code": 0,
  "ms": 813,
  "line": "OK capture pulses=748 freq=433.920",
  "data": {"pulses":748,"freq_hz":433920000,"rssi_dbm":-96.5}
}
```

| 字段 | 类型 | 说明 |
|---|---|---|
| `kind` | enum | `rx`/`tx`/`done`/`err`/`arm`/`disarm`/`link`/`sys` |
| `cseq` | u32 | 关联的客户端命令号;系统事件为 `0` |
| `ok` | 0/1 | `kind=err` 时必为 `0` |
| `code` | u16 | §3.8 错误码;`ok=1` 时为 `0` |
| `ms` | u32 | 该动作耗时 |
| `line` | text | ≤120 B ASCII 单行摘要(串口/日志同源);**不得承载结构化数据** |
| `data` | object | 结构化结果;按工具的 `status[]` 子集给 |

**事件环(写死)**:

| 规则 | 值 |
|---|---|
| 容量 | `limits.event_ring = 32` 条(环形,覆盖最旧) |
| 溢出 | 覆盖最旧 + `counters.event_drop++`;**不阻塞、不静默扩容** |
| HTTP/SSE 回放 | `GET /api/events?since=<seq>` 从环内回放;**`Last-Event-ID` 同义** |
| 超出环 | 回 `since_too_old:1` + 当前 `state`;客户端必须重新拉 `state`,不能假设补全 |
| BLE | **只推实时**,不回放;断连期间的丢失由客户端重连后读 `state` + `event_drop` 感知 |
| 频率 | 事件 ≤ 20 Hz(`limits.event_hz`),`log` ≤ 10 Hz;超出合并/丢弃并计数 |

### 3.5 `cmd`

HTTP:`POST /api/cmd`(200/202 + ack body) · BLE:一行。

```json
{
  "t": "cmd",
  "v": 1,
  "cseq": 17,
  "tool": "subghz.replay",
  "action": "capture",
  "params": {"freq": 433.92, "profile": 6},
  "arm": 0,
  "confirm": ""
}
```

| 字段 | 类型 | 必填 | 规则 |
|---|---|---|---|
| `cseq` | u32 | 是 | 客户端每链路单调递增,从 `1` 起;**重连必须重置为 1** |
| `tool` | text | 是 | 必须命中 `hello.tools[].id` |
| `action` | text | 是 | 必须命中该工具 `actions[].k` |
| `params` | object | 否 | 键必须命中 `params[].k`;**未声明的键 → `BAD_PARAM`**,不做模糊匹配 |
| `arm` | 0/1 | 否 | `actions[].arm=1` 的动作**必须** `arm=1`,否则 `NOT_ARMED` |
| `confirm` | text | 否 | `actions[].confirm=1` 的动作**必须**等于 `action` 原值,否则 `DANGER_CONFIRM` |

**队列**:深度 8(`limits.queue`);满 → `QUEUE_FULL`(503/`code=11`)。
**去重**:设备按 `(link_id, cseq)` 记最近 8 条;重复 `cseq` + 同 `tool/action` → 返回缓存 ack,**不重复执行**。
**危险动作二次确认**:`arm=1` + `confirm` 由 **UI** 保证用户真的确认过(Web/APP 上确认框;
Watch 800 ms 长按;TFT 长按/确认页)。设备只校验字段是否存在且匹配 —— **这是防误触,不是安全机制**
(`01-ui` 硬约束 6)。缺任一个字段即拒,不做"猜用户意图"的兼容。

### 3.6 `ack`

```json
{
  "t": "ack",
  "v": 1,
  "seq": 22,
  "cseq": 17,
  "ok": 1,
  "code": 0,
  "tool": "subghz.replay",
  "action": "capture",
  "accepted": 1,
  "busy_group": "",
  "ms": 3
}
```

| 字段 | 类型 | 说明 |
|---|---|---|
| `accepted` | 0/1 | `1` = **已受理入队**(不代表执行成功);最终结果走 `event kind=done` 或 `err` |
| `ok` | 0/1 | 受理成功与否 |
| `code` | u16 | §3.8 |
| `busy_group` | text | `code=7` 时给出占用的资源组,便于 UI 显示原因 |
| `ms` | u32 | 校验耗时 |

**两阶段语义(写死)**:`ack` = 受理;`event` = 结果。客户端不得把 `accepted=1` 显示成"已完成";
`tool.state=running` 才算进行中。`stop`/`disarm` 是**幂等**动作:idle 时也回 `ok=1,accepted=0`。

**实现(v1.1)**:任何 `stop=1` 的动作都返回 `accepted=0`;`stop` 本身不产生 `event`。
若它终止了一个正在运行的动作,该动作的 `done` 事件仍用**运行动作的 `cseq`**,由服务在
`stop` 处理后发出(例如 `ble.sniffer sniff` 的 done、`subghz.replay capture` 的 done)。
`divsvc::dispatch()` 对 `stop` 跳过资源组预检查,保证运行中也能停下。

### 3.7 查询消息 `get` / `tools` / `profiles`(additive)

| 消息 | HTTP | BLE | 说明 |
|---|---|---|---|
| `get` | — | `{"t":"get","v":1,"cseq":9,"what":"tools","page":0,"page_size":8}` | 分页取完整描述符/资料 |
| `tools` | `GET /api/tools` → `{"t":"tools","seq":N,"items":[...]}` | `{"t":"tools","seq":N,"cseq":9,"page":0,"pages":7,"items":[...]}` | `items` 元素 = §4 完整描述符 |
| `profiles` | `GET /api/profiles?kind=subghz\|ir` → `{"t":"profiles",...}` | `get.what="profiles"` | **未实现(MVP-1)**:404,客户端对 `ref` 参数回落自由输入;R6 补 |
| `rows` | —(div.13 历史) | `{"t":"get","what":"rows","tool":"wifi.scan","page":0,"page_size":8}` → `{"t":"rows",…}` | AP/BLE/NRF/SD 表格行快照(div.15 起实现,见下) |

**历史(v1.1,div.13)**：`GET /api/tools` 用 chunked 逐条输出,并接受**附加**查询
`?page=<n>&n=<1-16>`;缺省仍是一次返回 49 条。`GET /api/hello` 也用 chunked 分片输出
(49 条摘要逐条写),设备空闲堆 ~40 KB,一次性 16 KB 缓冲会失败。

**历史(v1.2,div.13)**：`GET /api/hello?lite=1` 只返回 caps/limits(约 2.8 KB,不含 49 条摘要),
供小堆/慢速客户端先进入 DIV 模式,再用 `/api/tools` 取全量;缺省仍返回完整 hello。
`/api/sse` 接受 `?since=<seq>`(与 `Last-Event-ID` 同义),重连时回放间隙事件。

`what` 枚举:`tools`/`profiles`/`rows`;未知 `what` → `BAD_PARAM`。`page_size` 1–12(BLE `tools`)/1–8(`rows`),BLE 默认 8。

### 3.7.1 `rows`(表格快照,div.15 实现)

只有 `stream.k="table"` 的工具可查,当前为 `wifi.scan`、`ble.scan`、`nrf.scanner`、
`subghz.saved`、`ir.saved`、`tools.sd_manager`。列顺序**恒等于**描述符 `stream.fields[].k` 顺序,客户端用它
渲染表头并交叉校验 `cols`。

```json
{"t":"rows","v":1,"seq":41,"cseq":9,"tool":"wifi.scan",
 "n":16,"page":0,"pages":2,
 "cols":["ssid","rssi","ch","auth"],
 "rows":[["Mark",-42,6,"WPA2"],["CMCC-2.4G",-58,11,"WPA*"]]}
```

| 字段 | 类型 | 约束 |
|---|---|---|
| `tool` | text | 必须是声明了 `stream.k="table"` 的工具 |
| `n` | u32 | **总行数**(不是本页行数) |
| `page`/`pages` | u32 | 0 基;BEL 一行最多 8 行,超过客户端续 `page+1` |
| `cols` | array\<text\> | 与 `stream.fields` 同序同长 |
| `rows` | array\<array\> | 值类型按 `stream.fields[].t`:`text` 字符串、`i16/u16/u32` 数字 |
| `truncated` | 0/1 | 可选;设备侧行数被 `stream.max` 截断时为 1 |

- 无数据 → `n=0`、`rows=[]`(不是错误)。
- 未声明表格的工具 → `ack.code=5`(`BAD_PARAM`)。
- 触发时机:客户端**选中表格工具时**拉一次;每次 `done`/`err` 后**再拉一次**(TFT 用同一 getter,
  不另存第二份数据)。
- `nrf.scanner` 只列 `hits>0` 的信道(最多 128 行);行内 `ch` 为 0–127。
`tools` 的 `hash` 必须与 `hello.tools_meta.hash` 一致;不一致时客户端**重新** `get` 全量(说明描述符变了)。

### 3.8 错误码

| code | 名 | HTTP | 含义 | 客户端动作 |
|---:|---|---|---|---|
| 0 | `OK` | 200/202 | 成功/已受理 | — |
| 1 | `BAD_JSON` | 400 | JSON 非法/缺必填 | 不重试 |
| 2 | `BAD_VERSION` | 400 | `v`/`proto` 不支持 | 提示更新客户端 |
| 3 | `UNKNOWN_TOOL` | 404 | 工具不在 registry | 刷新 `hello`/`tools` |
| 4 | `UNKNOWN_ACTION` | 400 | 动作未声明 | 不重试 |
| 5 | `BAD_PARAM` | 400 | 参数缺失/越界/类型错/未声明 | 不重试,按描述符修正 |
| 6 | `CAP_MISSING` | 409 | `caps` 不满足(无硬件) | 禁用按钮并显示原因 |
| 7 | `BUSY` | 409 | 资源组被占 / 旧功能在跑 | 500 ms 后重试 ≤1 次 |
| 8 | `NOT_ARMED` | 403 | 需要 `arm=1` | 先 ARM 再重发 |
| 9 | `DANGER_CONFIRM` | 403 | 缺/错 `confirm` | 重新二次确认 |
| 10 | `TIMEOUT` | 504 | 执行超时 | 幂等动作可重试 1 次 |
| 11 | `QUEUE_FULL` | 503 | 队列满(8) | 退避 1 s,≤2 次 |
| 12 | `AUTH_REQUIRED` | 401 | BLE 未鉴权 | 先 `auth` |
| 13 | `PIN_WRONG` | 401 | PIN 错误(累计 5 次断开) | 不重试 |
| 14 | `OTA_TARGET` | 409 | 镜像 `target`/`board` 不符 | 换正确镜像 |
| 15 | `HW_FAULT` | 500 | 驱动/总线错误 | 重试 1 次后上报 |
| 16 | `UNSUPPORTED` | 501 | 该传输不支持(如 BLE 频谱/大表格) | 换 HTTP/WiFi |
| 17 | `RATE_LIMIT` | 429 | 超过 `limits.*_hz` | 按窗口退避 |
| 18 | `LINK_LOST` | — | 运行中链路断开(设备侧事件) | 重连后读 `state` |

HTTP 状态码只是映射;**客户端以 `code` 判定**,不看 HTTP 文本。

### 3.9 超时、重试与 ARM/STOP

| 项 | 值 | 说明 |
|---|---|---|
| `cmd_ack_ms` | 300 | 超过则视作未受理;同 `cseq` 重发 ≤1 次 |
| 动作执行超时 | `action.timeout_ms`,默认 30000,范围 1000–120000 | 超时 → `event kind=err code=10` |
| SSE ping | 10000 ms | `: ping`;30 s 无任何帧 → 重连并 `since=last_seq` |
| BLE 鲜度 | state ≤5 Hz(空闲 1 Hz) | 10 s 无帧 → 视为断链 |
| `arm_ttl_ms` | 60000 | 空闲(无 cmd)60 s 自动 DISARM + `event kind=disarm` |
| `link_stop_ms` | 30000 | **运行中工具在全链路断开 30 s 后自动 STOP** + `event kind=link code=18` |
| 重试原则 | 只重试**幂等**动作(`capture`/`stop`/`query`);`danger=1` 动作**永不自动重试** | 重试必须复用同一 `cseq` |

**ARM/STOP 状态机**:

```text
DISARMED --arm(显式 UI 操作)--> ARMED --cmd(危险动作, 带 confirm)--> RUNNING
   ^                              |                                  |
   |                              +--ttl 60s / reload / link loss----+
   |                                                                 |
   +---------------------- STOP(idempotent) / disconnect ------------+
```

- **STOP 永远不需要 ARM/confirm**,任何状态都必须受理(idle 时 `accepted=0`)。
- APP/手表重连或退到后台**先发 STOP**(`01-ui` §7.1 同一规则);设备侧再用 `link_stop_ms` 兜底。
- ARM 是**每工具**的瞬时状态,不是全局权限;不发 `arm` 也能 `capture`(只读类)。

### 3.10 `limits`

```json
{
  "state_hz": 5,
  "event_hz": 20,
  "log_hz": 10,
  "event_ring": 32,
  "cmd_ack_ms": 300,
  "cmd_timeout_ms": 30000,
  "queue": 8,
  "line_max": 512,
  "arm_ttl_ms": 60000,
  "link_stop_ms": 30000,
  "heap_floor_b": 65536
}
```

`heap_floor_b` 以下:停止推送频谱/大表格,`state_hz` 降到 1,UI 显示 `LOW MEM`(05 §9 第 6 条)。

### 3.11 传输映射

| 对象 | BLE(JSON 行,v2.0 唯一外部传输) |
|---|---|
| GATT | service `5a3d0001-7c1f-4b8e-9a55-52464c414231`;RX `…0002`(write)、TX `…0003`(notify);广播名 `RF-Lab-DIV` |
| `hello` | 订阅 TX 后首行;`tools` 省略、只给 `tools_meta`(未订阅前不发,notify 会被丢弃) |
| `tools` | `get` 分页(`page_size` 默认 8):先 `{"t":"tools",page,pages,n}`,再**每条描述符一行** `{"t":"tool","item":{…}}` |
| `state` | 行通知,默认 **1 Hz**,上限 5 Hz |
| `event`/`log` | 行通知,无回放(从连接时 cursor 起) |
| `cmd` | 写入行,ack 通知 |
| `ack` | 行通知 |
| `auth` | `{"t":"auth","pin":"1234","cseq":N}`(也接受裸 `1234`)→ `{"t":"auth","ok":1}`;**5 次错误断开**;未鉴权命令回 `{"t":"err","code":12,"line":"auth first"}` |
| 分片 | 输入行 ≤512 B;输出逻辑行按 `MTU-3` 分片、以 `\n` 结束(描述符可 ~1 KB);手机要求 MTU≥247,手表 23 B 兼容 |
| 更新 | 无 BLE OTA;固件只经 USB `div_flash.py` |

**单连接**:BLE 只允许 1 个客户端;断开后重新广播。没有 HTTP/SSE 并发,也不再有
`conn_drop` 的 SSE 淘汰。

**BLE 实现约束(v2.0)**:解析/派发/通知都在主循环 `divrt::tick()` 执行(NimBLE 回调只入队一行);
`GRP_RADIO` 被占用或 legacy `while()` 功能运行时**暂停广播**,避免与 WiFi scan 抢驻留时间;
PIN 只是应用层门(无配对/加密)。`wifi.scan` 只临时开 STA 扫描,不建立上行,扫完恢复 WiFi off。

**发流控(v2.0,2026-12-13 实测定型)**:完整行先进 8 KB 发送环,**只在 `tick()` 里**按
`min(MTU-3,244)` 分片发,一次 tick 最多 4 片,并在 NimBLE msys 空闲块 `< 2` 时停手;
环满则丢弃新行并计入 `BLE INFO` 的 `drop=`。原因:连续 `notify()` 会打空 msys 池且
NimBLE-Arduino 1.4.2 的 `notify()` 返回 `void`,失败是**静默丢包** —— 真机上 12 条一页
只到 7 条 + 1 条残行,`tools` 头行丢失导致分页停在 24/49。修好后同一手机 MTU 255、
itvl 7 ms 下 49 条 **1.5 s** 到齐、0 残行。客户端收到单次写失败(如 Android status 17)
必须**重发同一分片**,不得丢弃整个队列或把控制台锁进 ERROR(div.15 客户端已如此)。

## 4. 工具描述符 schema

### 4.1 收紧原则(相对 05 §5.2)

| 收紧点 | 规则 |
|---|---|
| 字段集封闭 | 顶层 11 个字段;**未知字段拒绝**(服务端校验),客户端遇未知字段忽略 |
| 类型固定 | 5 种参数类型,不新增自定义类型;新增类型要 `tools.ver` +1 |
| 动作语义化 | `danger/arm/confirm` 三者关系由 schema + V 规则双保险 |
| 可校验 | 每条描述符必须过 JSON Schema + V1–V12;不过 = 构建失败,不是运行时降级 |
| 有预算 | 单条 ≤900 B;49 条合计 ≤24 KB(示例/实测值,见 D8) |
| 单源 | 描述符只在固件注册表定义一次;`hello.tools`/TFT 菜单/通用面板都读它 |

### 4.2 顶层字段表

| 字段 | 类型 | 必填 | 约束 |
|---|---|---|---|
| `id` | text | 是 | `^[a-z][a-z0-9]{0,15}(\.[a-z][a-z0-9_]{0,31})+$`,≤48 B,全局唯一;`<cat>.<name>` |
| `name` | text | 是 | 1–24 B UTF-8;设备端只英文,浏览器可本地化 |
| `cat` | enum | 是 | `wifi`/`ble`/`nrf`/`subghz`/`ir`/`rfid`/`gps`/`sys`(**8 类,写死**) |
| `caps` | array\<cap\> | 是 | 1–4 项,唯一,⊆ `caps.list` ∪ `caps` 注册表;决定 `gate` |
| `params` | array\<param\> | 否 | ≤8 项;`k` 唯一;默认 `[]` |
| `actions` | array\<action\> | 是 | 1–6 项;`k` 唯一;≥1 项 |
| `status` | array\<status\> | 否 | ≤8 项;`k` 唯一;通用面板只展示这些键 |
| `stream` | object | 否 | 无 `stream` = 无流;见 §4.6 |
| `limits` | object | 否 | `max_hz`/`buf`/`timeout_ms`;缺省取全局 |
| `phone_only` | 0/1 | 否 | `1` = 手表只显示 `PHONE ONLY`,不给动作 |
| `legacy` | 0/1 | 否 | `1` = 仍由旧 `while` 独占循环实现,新面板只镜像状态与启停;`0` = 服务层实现 |

> `gate` **不是描述符字段**,是 `hello.tools[]` 摘要的运行期计算值:
> `ok` / `cap_missing` / `busy` / `legacy_off`;它由 `caps.list` 与 `state.rf.groups` 实时算出,
> 客户端把它当**禁用原因**用,不要缓存成描述符的一部分。

### 4.3 参数类型(`params[]`)

| `t` | 专属字段 | 约束 | 通用面板控件 |
|---|---|---|---|
| `enum` | `v`(1–12 个标量)、`d` | `d ∈ v`;元素同类型(全 number 或全 string) | 下拉 |
| `range` | `min`、`max`、`step`、`d`、`unit` | `min < max`、`step > 0`、`d ∈ [min,max]` | 滑杆 + 数字输入 |
| `bool` | `d` | `d ∈ {0,1}` | 开关 |
| `text` | `maxlen`(1–64)、`pattern`(≤64 B regex)、`d` | 默认 `maxlen=24` | 输入框(设备端用 `KeyboardUI`) |
| `ref` | `kind` ∈ `subghz`/`ir`/`file`、`d` | 值由 `get.profiles` 提供 | 选择器 |

公共字段:`k`(1–16 B,`^[a-z][a-z0-9_]*$`)、`req`(0/1,默认 0)、`unit`(≤8 B)。

### 4.4 动作(`actions[]`)

| 字段 | 类型 | 必填 | 规则 |
|---|---|---|---|
| `k` | text | 是 | `^[a-z][a-z0-9_]{0,15}$`;同名动作内唯一 |
| `label` | text | 否 | ≤16 B;缺省按 `k` 大写 |
| `danger` | 0/1 | 是 | `1` = 发射/干扰/写盘/擦除;**必须** `arm=1` 且 `confirm=1` |
| `arm` | 0/1 | 是 | `danger=0` 时**必须为 0**(禁止无意义 ARM) |
| `confirm` | 0/1 | 是 | 客户端二次确认;`danger=0` 时必须为 0 |
| `stop` | 0/1 | 否 | `1` = 幂等停止动作;每个有长任务的工具应有一个 |
| `timeout_ms` | u32 | 否 | 1000–120000;缺省 30000 |
| `result` | enum | 否 | `event`(默认)/`none`(只有 ack 无结果事件) |

### 4.5 状态字段(`status[]`)

| 字段 | 类型 | 约束 |
|---|---|---|
| `k` | text | 1–16 B;唯一 |
| `t` | enum | `enum`/`bool`/`i16`/`u16`/`u32`/`i32`/`text` |
| `v` | array | 仅 `t=enum`:1–8 个字符串 |
| `unit` | text | ≤8 B,可选 |

通用面板把 `status[]` 渲染成 ≤8 格 key-value;`event.data` 只准带这些键(未知键忽略)。
**已批准的增量键(v1.1)**:`nrf.esb_sniff` 的 `last`(最后捕获的 payload hex)、
`ble.sniffer` 的 `drop`(丢弃计数);客户端按"未知键忽略"处理。
**v1.2**:表格行(AP/BLE/SD)不在 `status[]`/`event.data` 里,统一走 §3.7 `rows`;
客户端在 `done/err` 后与打开专用面板时各拉一次。

### 4.6 流(`stream`)

| 字段 | 类型 | 约束 |
|---|---|---|
| `k` | enum | `log` / `table` / `spectrum` / `map` |
| `max` | u16 | 1–512(保留条数,不是字节数) |
| `fields` | array | 仅 `table`:`k`+`t`,≤8 项 |

通用面板只实现 `log`/`table`;`spectrum`/`map` 需要专用面板,否则显示数值摘要 + `PHONE ONLY`
(05 §5.2)。BLE 传 `table` 超过 512 B → 只发前 N 行并置 `truncated:1`。

### 4.7 示例(在 05 §5.2 基础上收紧)

```json
{
  "id": "subghz.replay",
  "name": "Sub-GHz Replay",
  "cat": "subghz",
  "caps": ["cc1101"],
  "params": [
    {"k": "freq", "t": "enum", "v": [315, 433.92], "d": 433.92, "unit": "MHz", "req": 0},
    {"k": "profile", "t": "ref", "kind": "subghz", "req": 0}
  ],
  "actions": [
    {"k": "capture", "danger": 0, "arm": 0, "confirm": 0, "stop": 0, "result": "event"},
    {"k": "replay", "danger": 1, "arm": 1, "confirm": 1, "stop": 0, "result": "event"},
    {"k": "stop", "danger": 0, "arm": 0, "confirm": 0, "stop": 1, "result": "none"}
  ],
  "status": [
    {"k": "state", "t": "enum", "v": ["idle", "capturing", "replaying"]},
    {"k": "rssi", "t": "i16", "unit": "dBm"},
    {"k": "pulses", "t": "u32"}
  ],
  "stream": {"k": "log", "max": 100},
  "limits": {"max_hz": 1, "buf": 2048, "timeout_ms": 60000},
  "phone_only": 0,
  "legacy": 1
}
```

> 相比 05 §5.2:去掉 `arm:1` 单独存在(与 `danger` 绑定)、`freq` 只保留**实测可用**的 315/433.92、
> 补 `stop` 动作/`limits`/`legacy`、`status` 带单位。

### 4.8 校验规则 V1–V12(构建/主机测试必须全过)

| # | 规则 | 失败后果 |
|---|---|---|
| V1 | `id` 匹配正则且全局唯一 | 构建失败 |
| V2 | `cat` ∈ 8 类;`id` 前缀 = `cat` | 构建失败 |
| V3 | `caps` 非空、唯一、⊆ 注册表 | 构建失败 |
| V4 | `caps` 全在 `caps.list` → `gate="ok"`;否则 `gate="cap_missing"` | 运行期门控,不删描述符 |
| V5 | `actions` ≥1、`k` 唯一、`danger/arm/confirm` 关系成立 | 构建失败 |
| V6 | `danger=1` 的动作必须 `arm=1`、`confirm=1` | 构建失败 |
| V7 | `params.k` 唯一;每个 `t` 的专属字段齐全;`d` 在取值域内 | 构建失败 |
| V8 | `text.maxlen ≤ 64`;`range.step>0`;`enum.v` 长度 ≤12 | 构建失败 |
| V9 | `status` ≤8、`k` 唯一;`stream.max ≤512` | 构建失败 |
| V10 | `phone_only=1` 的工具必须有 ≤1 个 `danger=1` 动作(手表只能按住启停) | 构建失败 |
| V11 | 单条 ≤900 B;49 条合计 ≤24 KB | 构建失败(体积门) |
| V12 | 每条都能被通用面板完整渲染(5 种参数类型 + log/table) | 构建失败 |

V4 是唯一"运行期"规则:**无硬件不等于删工具**。工具恒在 49 条里,只是 `gate=cap_missing`。

### 4.9 JSON Schema 片段(draft 2020-12)

```json
{
  "$schema": "https://json-schema.org/draft/2020-12/schema",
  "$id": "https://rflab.local/schema/div-tool-1.json",
  "title": "DIV tool descriptor v1",
  "type": "object",
  "additionalProperties": false,
  "required": ["id", "name", "cat", "caps", "actions"],
  "properties": {
    "id": {"type": "string", "maxLength": 48, "pattern": "^[a-z][a-z0-9]{0,15}(\\.[a-z][a-z0-9_]{0,31})+$"},
    "name": {"type": "string", "minLength": 1, "maxLength": 24},
    "cat": {"enum": ["wifi", "ble", "nrf", "subghz", "ir", "rfid", "gps", "sys"]},
    "caps": {"type": "array", "minItems": 1, "maxItems": 4, "uniqueItems": true,
             "items": {"enum": ["display","touch","pcf","i2c","sd","ir","led","cc1101","nrf24","wifi","ble","http","sse","serial","gps","rfid","battery"]}},
    "params": {"type": "array", "maxItems": 8, "items": {"$ref": "#/$defs/param"}},
    "actions": {"type": "array", "minItems": 1, "maxItems": 6, "items": {"$ref": "#/$defs/action"}},
    "status": {"type": "array", "maxItems": 8, "items": {"$ref": "#/$defs/status"}},
    "stream": {"$ref": "#/$defs/stream"},
    "limits": {"$ref": "#/$defs/limits"},
    "phone_only": {"type": "integer", "enum": [0, 1], "default": 0},
    "legacy": {"type": "integer", "enum": [0, 1], "default": 0}
  },
  "$defs": {
    "key": {"type": "string", "maxLength": 16, "pattern": "^[a-z][a-z0-9_]*$"},
    "param": {
      "type": "object", "additionalProperties": false, "required": ["k", "t"],
      "properties": {
        "k": {"$ref": "#/$defs/key"},
        "t": {"enum": ["enum", "range", "bool", "text", "ref"]},
        "v": {"type": "array", "minItems": 1, "maxItems": 12},
        "min": {"type": "number"}, "max": {"type": "number"},
        "step": {"type": "number", "exclusiveMinimum": 0},
        "d": {},
        "req": {"type": "integer", "enum": [0, 1], "default": 0},
        "unit": {"type": "string", "maxLength": 8},
        "maxlen": {"type": "integer", "minimum": 1, "maximum": 64},
        "pattern": {"type": "string", "maxLength": 64},
        "kind": {"enum": ["subghz", "ir", "file"]}
      },
      "allOf": [
        {"if": {"properties": {"t": {"const": "enum"}}, "required": ["t"]}, "then": {"required": ["v"]}},
        {"if": {"properties": {"t": {"const": "range"}}, "required": ["t"]}, "then": {"required": ["min", "max"]}},
        {"if": {"properties": {"t": {"const": "text"}}, "required": ["t"]}, "then": {"required": ["maxlen"]}},
        {"if": {"properties": {"t": {"const": "ref"}}, "required": ["t"]}, "then": {"required": ["kind"]}}
      ]
    },
    "action": {
      "type": "object", "additionalProperties": false, "required": ["k", "danger", "arm", "confirm"],
      "properties": {
        "k": {"type": "string", "maxLength": 16, "pattern": "^[a-z][a-z0-9_]{0,15}$"},
        "label": {"type": "string", "maxLength": 16},
        "danger": {"type": "integer", "enum": [0, 1]},
        "arm": {"type": "integer", "enum": [0, 1]},
        "confirm": {"type": "integer", "enum": [0, 1]},
        "stop": {"type": "integer", "enum": [0, 1]},
        "timeout_ms": {"type": "integer", "minimum": 1000, "maximum": 120000},
        "result": {"enum": ["event", "none"]}
      },
      "allOf": [
        {"if": {"properties": {"danger": {"const": 1}}, "required": ["danger"]},
         "then": {"properties": {"arm": {"const": 1}, "confirm": {"const": 1}}}},
        {"if": {"properties": {"danger": {"const": 0}}, "required": ["danger"]},
         "then": {"properties": {"arm": {"const": 0}, "confirm": {"const": 0}}}}
      ]
    },
    "status": {
      "type": "object", "additionalProperties": false, "required": ["k", "t"],
      "properties": {
        "k": {"$ref": "#/$defs/key"},
        "t": {"enum": ["enum", "bool", "i16", "u16", "u32", "i32", "text"]},
        "v": {"type": "array", "minItems": 1, "maxItems": 8, "items": {"type": "string"}},
        "unit": {"type": "string", "maxLength": 8}
      }
    },
    "stream": {
      "type": "object", "additionalProperties": false, "required": ["k", "max"],
      "properties": {
        "k": {"enum": ["log", "table", "spectrum", "map"]},
        "max": {"type": "integer", "minimum": 1, "maximum": 512},
        "fields": {"type": "array", "maxItems": 8,
                   "items": {"type": "object", "additionalProperties": false,
                             "required": ["k", "t"],
                             "properties": {"k": {"$ref": "#/$defs/key"},
                                            "t": {"enum": ["i16","u16","u32","i32","text"]}}}}
      }
    },
    "limits": {
      "type": "object", "additionalProperties": false,
      "properties": {
        "max_hz": {"type": "number", "exclusiveMinimum": 0, "maximum": 50},
        "buf": {"type": "integer", "minimum": 64, "maximum": 4096},
        "timeout_ms": {"type": "integer", "minimum": 1000, "maximum": 120000}
      }
    }
  }
}
```

JSON Schema 表达不了的规则(`d ∈ v`、`min<max`、`k` 唯一、`id` 前缀 = `cat`、体积门、
`gate` 计算)由 **V1–V12 + 主机测试**兜住,不能只靠 schema。

## 5. 49 工具验收

### 5.1 计数口径

| 项 | 值 |
|---|---|
| 工具总数 | **49**(上游 8 大类)|
| 描述符条数 | **49**(不含 LEGACY 兜底入口) |
| 可用条数 | 49 − 缺硬件工具数(`gate=cap_missing`);**本机至少 `rfid`/`gps` 类工具会被门控** |
| 计数来源 | 2026-12-05 tool-inventory 从 `firmware-div/src` 菜单逐项枚举;§5.3.1 已注入 49 条 |
| 唯一既有锚点 | `subghz.replay`(05 §5.2 示例)+ `wifi.scan`/`wifi.monitor`/`ble.scan`/`nrf.spectrum`/`ir`/`sys` 专用面板名(05 §5.2) |

### 5.2 `hello.tools` 验收

| # | 判据 | 判定方式 |
|---|---|---|
| A1 | `hello.tools_meta.n` **= 49**;BLE `get tools` 分页重组后 49 条 | 设备 BLE + 主机 |
| A2 | 每条都有非空 `caps`(1–4)与 `actions`(1–6) | jq 断言 |
| A3 | 每条都过 §4.9 schema + V1–V12 | 主机测试 |
| A4 | 缺硬件工具 `gate="cap_missing"`,**仍在 49 条内** | 与 `caps.list` 比对 |
| A5 | 没有专用面板的工具,参数/动作/状态 100% 落在 5 类参数 + log/table | 通用渲染器主机测试遍历 49 条 |
| A6 | 所有 `danger=1` 动作都 `arm=1 ∧ confirm=1` | V6 |
| A7 | BLE `get` 分页重组后 49 条唯一 id;`hash` 与 `hello.tools_meta.hash` 一致 | 设备 + 主机 |
| A8 | `subghz.replay` 作为金标准描述符逐字段通过 | 主机测试固定样例 |
| A9 | 单条 ≤900 B、合计 ≤24 KB | 体积门 |
| A10 | 49 条在控制台工具列表可达(搜索/分类/收藏) | 设备截图 |
| A11 | `phone_only`/`legacy` 标记正确,手表显示 `PHONE ONLY`、旧实现页显示 `LEGACY` | 设备 + 三端 |
| A12 | 契约测试脚本(`firmware-div/tools/div_contract_test.py`)覆盖 A1–A9 | CI `div-build` |

### 5.3 8 大类计数(49 条已注入)

| `cat` | 中文 | 服务(计划) | 工具数 | caps 门 | 专用面板 | 备注 |
|---|---|---|---:|---|---|---|
| `wifi` | WiFi | `services/wifi` | **11** | `wifi` | `wifi.scan`、`wifi.monitor` | monitor 会关 AP → HTTP 断 |
| `ble` | 蓝牙 | `services/ble` | **9** | `ble` | `ble.scan` | 干扰/伪装会断 BLE 控制面 |
| `nrf` | 2.4 GHz | `services/nrf` | **6** | `nrf24` | `nrf.spectrum` | #2 发射弱;涉 #3 时要占 `ir` 组 |
| `subghz` | 亚 GHz | `services/subghz` | **5** | `cc1101` | `subghz.replay` | 315/433.92 MHz 已验;其他频率未验 |
| `ir` | 红外 | `services/ir` | **3** | `ir` | `ir` | 与 NRF#3 互斥 |
| `rfid` | RFID/NFC | `services/rfid` | **8** | `rfid` | — | 无模块 → `cap_missing` |
| `gps` | GPS | `services/gps` | **2** | `gps` | — | 无模块 → `cap_missing` |
| `sys` | 系统/工具 | `services/sys` | **5** | `sd`/`serial` | `sys` | SD/日志/更新/设置 |
| **合计** | | | **49** | | | 各行数字由清单回填;合计必须等于 49 |

> 本表定**结构和计数**;49 条明细见 §5.3.1。计数口径:源码菜单行 **48** + `Settings` = **49**
> (About 不计);官方 8 类与主菜单 8 格不是同一组。

### 5.3.1 49 条描述符清单(2026-12-05 注入)

口径:源码菜单 48 行 + `sys.settings`;`About` 不计。`caps` 只列功能性依赖,显示/触摸/PCF
是全局输入,不逐条重复;`danger`:0 只读/本机配置,1 主动发射/写卡且可逆,2 干扰/未授权/不可逆。
`ble.jammer` 与 `nrf.proto_kill` 虽在 Bluetooth 菜单,实际占用 **3×NRF24**,`caps` 必须写 `nrf24`。

| id | 名称 | cat | caps | danger | 备注 |
|---|---|---|---|---|---|
| `wifi.packet_monitor` | Packet Monitor | wifi | wifi,sd | 0 | SD 可选;PCAP 流 |
| `wifi.beacon_spam` | Beacon Spammer | wifi | wifi | 2 | 37 个内置 SSID,不可新增 |
| `wifi.deauth` | WiFi Deauther | wifi | wifi | 2 | 目标 AP 选择 |
| `wifi.probe_flood` | Probe Flood | wifi | wifi | 2 | 随机 MAC |
| `wifi.deauth_detect` | Deauth Detector | wifi | wifi | 0 | 监听/事件 |
| `wifi.scan` | WiFi Scanner | wifi | wifi | 0 | 表格+详情 |
| `wifi.captive_portal` | Captive Portal | wifi | wifi,sd | 2 | 凭据表/导出 |
| `wifi.hidden_ssid` | Hidden SSID Revealer | wifi | wifi | 2 | 仅 Force 发 deauth |
| `wifi.wps_scan` | WPS Scanner | wifi | wifi | 0 | 只扫描 |
| `wifi.arp_scan` | ARP Scanner | wifi | wifi | 1 | 需加入目标网络 |
| `wifi.karma` | Karma Attack | wifi | wifi | 2 | 学习/门户 |
| `ble.jammer` | BLE Jammer | ble | nrf24 | 2 | 实际 3×NRF24;不要写 ble |
| `ble.spoofer` | BLE Spoofer | ble | ble | 1 | 21 设备名/5 广播型 |
| `ble.sour_apple` | Sour Apple | ble | ble | 2 | 自动循环 |
| `ble.airtag_spoof` | AirTag Spoofer | ble | ble | 2 | 两型号 |
| `ble.airtag_sniff` | AirTag Sniffer | ble | ble | 0 | 列表 |
| `ble.sniffer` | Sniffer | ble | ble | 0 | 异常事件 |
| `ble.scan` | BLE Scanner | ble | ble | 0 | 表格+详情 |
| `ble.ducky` | BLE Rubber Ducky | ble | ble,sd | 1 | S3-only;脚本在 SD |
| `ble.skimmer` | Skimmer Detect | ble | ble | 0 | 可疑模块名 |
| `nrf.scanner` | Scanner | nrf | nrf24 | 0 | 128 信道频谱 |
| `nrf.proto_kill` | Proto Kill | nrf | nrf24 | 2 | 实际 3×NRF24 |
| `nrf.esb_sniff` | ESB Sniffer | nrf | nrf24,sd | 0 | 日志可选 |
| `nrf.esb_replay` | ESB Replay | nrf | nrf24 | 1 | 捕获/重放 |
| `nrf.mousejack_scan` | MouseJack Scan | nrf | nrf24 | 0 | 需目标接收器 |
| `nrf.mousejack_inject` | MouseJack Inject | nrf | nrf24 | 2 | 6 条内置 payload |
| `subghz.replay` | Replay Attack | subghz | cc1101,sd | 1 | 18 频点;profile 存 SD |
| `subghz.jammer` | SubGHz Jammer | subghz | cc1101 | 2 | Auto/Manual;Cont/Noise |
| `subghz.brute` | De Bruijn / Brute | subghz | cc1101 | 2 | Bits/Pulse/Proto |
| `subghz.jam_detect` | Jamming Detector | subghz | cc1101,sd | 0 | RSSI/Duty |
| `subghz.saved` | Saved Profile | subghz | cc1101,sd | 1 | `/subghz/*.bin` + Flipper `.sub`(Key/RAW) |
| `ir.record` | Record | ir | ir,sd | 1 | 采样/保存/重放 |
| `ir.saved` | Saved Profile | ir | ir,sd | 1 | `/ir/ir_*.bin`(DIVIR1 + 上游 IRR1;list/send) |
| `ir.universal` | Universal Controller | ir | ir,sd | 1 | 内置+`/ir_profiles.json` |
| `rfid.reader` | Card Reader | rfid | rfid | 0 | 无 PN532 → cap_missing |
| `rfid.clone` | Card Clone | rfid | rfid | 1 | 源卡+空白卡 |
| `rfid.erase` | Erase | rfid | rfid | 1 | Classic block4 |
| `rfid.dump` | Dump | rfid | rfid | 0 | Classic/UL/NTAG |
| `rfid.decode_access` | Decode Access | rfid | rfid | 0 | block7 trailer |
| `rfid.jam_reader` | Jam Reader | rfid | rfid | 2 | 干扰外部 reader |
| `rfid.tag_disrupt` | Tag Disrupt | rfid | rfid | 2 | 可 brick 卡 |
| `rfid.disrupt_emulate` | Disrupt Emulate | rfid | rfid | 2 | FF/00/random |
| `gps.wardriver` | Wardriver | gps | gps,sd,wifi,ble | 0 | 无 SD/模块直接退 |
| `gps.sat_scan` | Satellite Scanner | gps | gps | 0 | NMEA 诊断 |
| `tools.serial` | Serial Monitor | sys | serial | 0 | 5 档波特率 |
| `tools.firmware_update` | Update Firmware | sys | sd,wifi | 1 | SD/Web OTA;不可逆 |
| `tools.touch_calib` | Touch Calibrate | sys | touch,sd | 0 | 四点校准 |
| `tools.sd_manager` | SD File Manager | sys | sd | 0 | 浏览/删除 |
| `sys.settings` | Settings | sys | sd,led,touch | 0 | Brightness/Theme/Accent/NeoPixel/Auto Scan |

> 计数:Wi-Fi 11 + Bluetooth 9 + 2.4GHz 6 + Sub-GHz 5 + IR 3 + RFID 8 + GPS 2 + Device&System 5 = **49**。
> `danger` 分布:0=21 / 1=12 / 2=16。所有 49 条都必须在 `hello.tools` 中,缺硬件只改 `gate`,不删条目。

### 5.4 通用面板保底(写死)

- 通用面板 = `hello.tools` 摘要 + `get tools` 详情 → 参数控件 + 动作按钮 + ≤8 格状态 + log/table。
- **不允许**为单个工具在通用面板里写 `if (tool=="xxx")` 分支;特殊体验只能靠**专用面板**(12 个)。
- `stream.k=spectrum|map` 且无专用面板:`PHONE ONLY` + 数值摘要(不画假频谱)。
- `phone_only=1`:手表完全不给动作,显示 `PHONE ONLY // use phone`。
- `legacy=1`:新面板只镜像 `state`/`event` 并转发 `start`/`stop`;参数编辑走 TFT 旧页;
  页面显示 `LEGACY` 标签,避免让人以为参数已迁移。
- `gate≠ok`:按钮禁用 + 原因文案(`CAP MISSING`/`BUSY: ir`/`LEGACY RUNNING`),**不隐藏工具**。

## 6. 版本、兼容与安全

### 6.1 版本字段

| 字段 | 格式 | 说明 |
|---|---|---|
| `fw` | `^[0-9]+\.[0-9]+\.[0-9]+-div\.[1-9][0-9]*$` | 如 `0.8.0-div.1`;**tag = `v` + fw** |
| tag | `v<ver>-div.<n>` | `master` 的 `v0.8.0` 不会被 DIV 占用;DIV 分支**禁止**打裸 `v0.8.0` |
| `build` | `<7位短哈希>[+]` | `+` = dirty 工作区 |
| `ui` | 字符串 | v2.0 为 `tft1`(设备页面已移除);div.13 曾为 `web/` 页面 hash |
| `proto` | 小整数 | 信封语义版本;R3 = `1`(与 C3 相同),破坏性变更才 +1 |
| `tools_meta.ver` | 小整数 | 描述符 schema 版本;新增参数类型/字段语义 → +1 |
| `caps.ver` | 小整数 | caps 结构版本 |

`fw` 与 `proto` 是**两条轴**:固件修 bug 不动 `proto`;加字段不动 `proto`;删/改字段才动 `proto`。

### 6.2 proto bump 规则(只增不减)

| 变更 | `proto` | `tools_ver`/`caps.ver` | 备注 |
|---|---|---|---|
| 新增可选字段 / 新增枚举值 / 新增工具 | 不变 | 视情况 | 旧客户端忽略未知字段(01-ui §3.2) |
| 新增参数类型 / 动作字段语义变化 | 不变 | `tools_ver` +1 | 旧客户端按未知类型禁用该参数 |
| 删除/重命名字段、改字段类型/单位、改必填性 | **+1** | 视情况 | 旧客户端必须能降级显示 `state` |
| 改 `seq` 语义 / 信封结构 | **+1** | — | 需同步 `01-ui` 记录 |
| 改错误码含义 | **+1** | — | 新增错误码不算 |

**旧客户端最低义务**:新固件下至少能显示 `state`、事件日志、以及已知工具;未知工具/参数禁用而非崩溃。

### 6.3 兼容矩阵

| 客户端 | 固件 | 期望行为 |
|---|---|---|
| 旧 Web(无 DIV 面板) | 新 DIV | 读 `target=div` + `caps/tools` → 显示工具列表;缺专用面板走通用面板 |
| 新 Web | 旧 C3 固件 | `target=c3` → 走 C3 码库 UI;`tools` 缺失 → 不显示工具页 |
| APP 冻结页 | 设备固件 | `hello.ui` 不一致 → 顶部提示"页面已随固件更新,请刷新";`proto` 不兼容 → 阻断并提示更新 APP |
| 手表 | 固件 | 只依赖 `hello/state/event/cmd/ack` 子集;`phone_only`/BLE 超限均显示 `PHONE ONLY` |
| 任意 | 构建设备页面 | 页面同源(`build_web.py --check`),不允许分支私有 HTML |

### 6.4 安全边界(写死,不夸大)

| 项 | 是什么 | 不是什么 |
|---|---|---|
| HTTP | 无登录;AP 密码 / 局域网可达性是第一道门(01-ui 硬约束 6) | 不是鉴权、不是 TLS、不是账号体系 |
| BLE PIN | 4 位数字,应用层门,错了 5 次断开 + 退避 | **不是链路加密**;抓包可见明文 |
| `ARM` | 防误触的 UI 状态 + 设备侧字段校验 | 不是权限门 / 不是 RF_KILL(01-ui §1) |
| 确认框 | 客户端本地交互;设备只校验 `arm`+`confirm` 字段 | 不能证明"操作者已阅读授权提示" |
| OTA | token + 物理确认 + SHA-256(**规划/部分未实现**) | 不是签名、没有 secure boot |
| 攻击类 | UI 显示 `AUTHORIZED DEVICES ONLY` | 不是地理围栏/合规门控 |

**两处必须写进 UI 的提示**:① 每个 `danger=1` 确认框;② 攻击类工具页脚。文案英文,
不改写为"实验模式"等委婉语。

### 6.5 OTA target 分离

| 规则 | 内容 |
|---|---|
| manifest 字段 | `project:"rf-lab"`、`target:"div"`、`board:"esp32-div-v2"`、`fw`、`sha256`、`size` |
| 设备校验 | 写入前比对 `target`+`board`;不符 → `code=14 OTA_TARGET`,**不写任何槽** |
| 分区 | DIV 用自己的 `partitions-div.csv`(app0/app1 各 3264 KB),不复用 C3 表 |
| APP | **永不**更新设备固件(01-ui §3.5 同一规则);只走自己的 Release 自更新 |
| 交叉升级 | 禁止:C3 的 `v0.8.0` 镜像不刷 DIV;DIV 镜像不刷 C3;客户端按 `hello.target` 选择面板与 manifest |

## 7. R3 验收与未决项

### 7.1 R3 完成定义(DoD)

| 层 | 通过标准 | 证据形态 |
|---|---|---|
| **Build** | `pio run -e div` 绿;镜像 ≤ 1,900,000 B(表不变)或 ≤50% 槽;`check_partitions.py` PASS | CI run + 大小数字 |
| **Host** | 49 条描述符过 schema+V 规则;金标准样例;信封序列化/解析单测;通用渲染器遍历 49 条;`build_web.py --check`;`gen_ui_tokens.py --check` | 主机测试输出 |
| **Device** | `curl /api/hello` 返回 49;SSE 收到 `hello/state`;BLE 连接/分页/PIN;5 Hz 上限;ARM/STOP/超时/错误码;`cap_missing` 门控;记录 heap | 串口日志 + 截图 + 原始 JSON |
| **未验证(必须标注)** | 手机 APP/手表端到端、WiFi monitor 时的 HTTP 断连、SD 热插拔后的重挂载、攻击类实际发射效果 | 列表,不写成"已实现" |

**诚实条款**:R3 只证明"契约存在且自洽"。任何"能扫到/能收到"都不得写成"能复现/能控制";
49 条描述符 ≠ 49 个服务已实现(`legacy=1` 的仍是旧 `while` 循环)。

### 7.2 未决项(需评审)

| # | 决策点 | 现状/冲突 | 建议 |
|---|---|---|---|
| D1 | **TFT 朝向**:`caps.display` 写 240×320 竖屏,但上游 `TFT_ROTATION=2`(横屏 320×240),R1 触摸校准是在竖屏下取的 | 05 §1.1 写横屏;evidence §1.10 按 240×320 竖屏测映射 | 以**竖屏 240×320** 为契约值;若改横屏必须重跑触摸校准并写新 evidence |
| D2 | **`caps` 由数组改对象**(`caps.list` + 明细) | 05 §5.2 写 `caps:[...]`;明细需要嵌套 | 接受对象 + `caps.list`;客户端只用 `list` 做门控 |
| D3 | **`hello.tools` 放摘要还是全量** | 05 §5.2 示例暗示全量;49 条全量约 20–30 KB,BLE 一条放不下 | 摘要进 hello,完整描述符走 `GET /api/tools` / BLE `get` 分页 |
| D4 | **事件环 32 + HTTP 回放** | 01-ui 无环容量概念;C3 用主机测试里的环形缓冲 | 32 为最低契约;实现可增大,客户端不得假设回放窗口 |
| D5 | **`legacy` 语义** | 05 §5.3 只说"旧菜单保留" | 定义为"仍由旧 `while` 循环实现、新面板只镜像";R3 阶段全部为 1 |
| D6 | **ARM TTL 60 s / 链路断开 30 s 自动 STOP** | 01-ui 只有"重连先 STOP",无自动 disarm | 接受;属防误触,不写成安全机制 |
| D7 | **NRF #2 发射弱如何进入 UI** | `tx=weak` 是能力等级,不是错误 | 发射类工具默认 #1/#3;#2 只用于接收/频谱,UI 标注 `TX WEAK` |
| D8 | **描述符体积预算**:单条 900 B / 合计 24 KB vs 05 §6.2 预估 5–10 KB | 05 的预估偏乐观 | R3 实测后回填;超预算先砍 `label`/`unit`,不砍参数语义 |
| D9 | **49 条工具清单** | 已回填 §5.3.1(48 菜单 + `sys.settings`) | 已解决;后续改动必须保持 49 与 8 类计数 |
| D10 | **`rfid`/`gps` 无硬件是否保留工具入口** | 05 §5.3 "无硬件也画按钮"被 01/05 §1.5 否定 | 保留描述符、`cap_missing` 禁用、显示原因(不隐藏) |
| D11 | **BLE 是否 bond/配对** | 05 §11.9 未定 | 建议不做 bond,保持应用层 PIN(兼容成本最低) |
| D12 | **官网是否展示攻击类** | 05 §11.5 文案决策 | 设备 UI 全量;官网仍以测量/实验为主 |

### 7.3 本规格不包含(避免误读)

- 不包含 `firmware-div` 的 TFT 外壳/`ui_kit`/`services`/`console` 实现(评审后才开工)。
- 不包含桥接/读屏/输入注入的任何设计。
- 不包含 APP/手表的界面设计(只约束它们消费的契约子集)。
- 不包含 OTA 的完整实现(只定 `target` 分离与错误码)。
- 不新增计划项:未完成测试登记在 `02-plan.md` §5.7;证据写 `docs/evidence/`(只增不改)。

### 7.4 评审清单(评审时逐条回答)

1. D1 朝向:DIV 的 TFT 外壳按竖屏还是横屏?(影响触摸校准与所有布局)
2. D2 `caps` 对象化是否接受?(不接受就要把 `nrf24[]` 塞进字符串数组,明细无处放)
3. D3 `hello.tools` 摘要 + `get` 全量的拆分是否接受?
4. D5 `legacy` 语义是否就是"旧实现镜像"?
5. D7 `tx=weak` 是否足以表达 #2,还是要单独 `nrf24#2.tx` 工具级门控?
6. D8 描述符体积预算是否可接受(24 KB 与 05 §6.2 的 5–10 KB 有差距)?
7. D9 工具清单由谁、何时注入?(这是 A1/A4/A9 的前提)
8. D10 `rfid`/`gps` 入口保留是否与"不画假按钮"冲突?(本文口径:保留入口 + 禁用 + 原因)

---

**变更记录**

| 版本 | 日期 | 变更 |
|---|---|---|
| v1 | 2026-12-05 | 首版:R3 契约草案(caps 矩阵来自 evidence §1.10/§1.13/§1.14/§1.15;消息/描述符/49 条验收/版本安全/未决) |
