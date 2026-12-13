# DIV 手机控制台可用性修复(§0.5/§2.1 诚实门控 + 分类,2026-12-13)

前置:[`2026-12-13-div-rows-table.md`](2026-12-13-div-rows-table.md) ·
契约:[`../06-div-ui-contract.md`](../06-div-ui-contract.md) §0.5(不隐藏工具)、§2.1(只点亮实测能力)、
§4(`gate`/`legacy` 字段)、§3.8(错误码)

**问题**:控制台拿到 49 条描述符后**完全忽略 `gate` 与 `legacy`**,把 37 个未桥接的 legacy 工具
和缺硬件工具(RFID/GPS、无卡时的 SD 类)渲染成可点按钮 —— 用户点了只会收到
`code=16`/`code=6`,这正是"操作逻辑不好用"的另一半。

## 改动(仅客户端,不涉及固件)

| 改动 | 说明 |
|---|---|
| 分类 chip | `全部 49 / wifi 11 / ble 9 / nrf 6 / subghz 5 / ir 3 / rfid 8 / gps 2 / sys 5`,带计数,点选即筛选(49 条不再靠翻) |
| `旧` 徽标 + 禁用 | `legacy=1` 的工具在列表与详情都标 `旧`;**动作按钮禁用**,说明写"未桥接:请在设备屏幕选 OPEN LEGACY 操作" |
| `缺` 徽标 + 禁用 | `gate!="ok"` 标 `缺`,按钮禁用,说明带上 `gate` 值(`cap_missing`) |
| STOP 永远可点 | `stop` 动作不受禁用影响(幂等,是丢失状态时唯一的退出手段,契约 §3.6) |
| 默认选中 | 优先选第一个"非 legacy 且 gate=ok"的工具 |

## 上机验证(手机 realme RMX3706 / Android 16,固件 0.8.0-div.16)

```bash
python3 firmware-div/tools/div_ble_check.py --screens docs/evidence/img/div-console-ux-2026-12-13
```

| 项 | 结果 |
|---|---|
| 回归(13 项) | **13/13 PASS**(连接/PIN/49 工具/state/cmd/STOP/rows 表格) |
| chip 计数 | `["全部 49","wifi 11","ble 9","nrf 6","subghz 5","ir 3","rfid 8","gps 2","sys 5"]` |
| legacy 门控 | 选 `rfid.reader` → 说明"未桥接:请在设备屏幕选 OPEN LEGACY 操作",`OPEN` 按钮 `disabled=true` |
| 分类筛选 | 点 `subghz 5` → 列表变 `Replay Attack / SubGHz Jammer / De Bruijn / Jamming Detector / Saved Profile` |
| 截图 | [`img/div-console-ux-2026-12-13/`](img/div-console-ux-2026-12-13/)(chips、缺硬件详情、subghz 分类) |

## 附:错误码实测(顺手把 danger 门控探清楚)

对原生工具 `subghz.replay` 直接发命令,观察设备回码(纠正上一份证据里"code=16 是 danger 拒绝"的措辞):

| 发送 | 回码 | 含义 |
|---|---|---|
| `{"t":"cmd","tool":"subghz.replay","action":"replay"}` | **8** | `NOT_ARMED`:需要 `arm=1` |
| 加 `"arm":1` | **9** | `DANGER_CONFIRM`:需要 `confirm="replay"` |
| 加 `"arm":1,"confirm":"replay"` | **5** | `BAD_PARAM`:缺 `profile` 参数(ref 无值) |
| legacy `subghz.jammer` + `arm`/`confirm` | **16** | `UNSUPPORTED`:仍是 legacy,没有命令桥 |
| `wifi.scan` + 未声明动作 `nope` | **4** | `UNKNOWN_ACTION` |

**结论**:设备侧 danger 门控(§3.5)按 8→9 逐级生效;`code=16` 只代表"没桥接",
不能当作门控证据 —— 这也是为什么客户端必须自己按 `max(action, tool)` 的 `danger` 弹确认框。

## 追加:参数面板与 danger 规则的二次修正

第一次上机跑 subghz 参数面板时暴露了我自己引入的过度门控:**按 `max(动作, 工具) danger`
判断**会把 `subghz.replay` 的 `capture`(动作 danger=0、工具 danger=1)也拦下来,页面写
`危险动作:先勾选 ARM`,而设备本身对 capture 根本不要求 ARM。

改成两条规则:

| 规则 | 例子 |
|---|---|
| 动作自身的 `danger` 永远门控 | `replay`(danger 1)、`delete`、`send` |
| **工具级 `danger=2`** 才把所有动作都当危险 | `subghz.jammer`(工具 2、`open` 动作 0) |
| 工具级 `danger=1` 只表示"有危险动作",不拦 benign 动作 | `subghz.replay.capture` 不再要求 ARM |

重测(手机,div.16):

```text
09:03:31  >> subghz.replay capture {"freq":315,"repeat":3}
09:03:31  OK subghz.replay capture ms=0
09:03:31  ACK 8 code=0                    ← 未勾 ARM 也能 capture
09:03:41  >> subghz.replay replay {"freq":315,"repeat":3}   ← 勾 ARM 后才发
(确认框正文 ARM=1, confirm=replay)
```

即:**参数面板(enum 315 / range 3)传值正确、danger 分级正确**。

## 追加发现:CC1101 一次 capture 后不再响应(未解决)

同一次会话里,`capture` 之后所有 CC1101 操作都回 `CC1101 NO RESPONSE (miso timeout)`:

```text
09:03:42  ERR subghz.replay replay CC1101 NO RESPONSE (miso timeout)
09:04:39  ERR subghz.replay replay CC1101 NO RESPONSE (miso timeout)
09:05:12  ERR subghz.replay capture CC1101 NO RESPONSE (miso timeout)
串口 SUBGHZ TXTEST -> [sg] tx cfg fail: CC1101 NO RESPONSE (miso timeout)
```

- **ESP32 复位也不恢复**(`DTR/RTS` 复位后 TXTEST 仍失败)→ 不是 MCU 侧残留状态。
- 该 MISO 等待在 `div_svc_subghz.cpp::ccWaitMiso()`(等待 SO 拉低,超时即报错),
  CS 每次操作都会拉高,所以不是"事务没关"。
- 待验证的假设:**CC1101 模块侧卡死,只有整机断电才恢复**(MCU 复位不给模块断电)。
  需要人工拔插 USB 一次后复测 `SUBGHZ TXTEST`。

**结论(同日晚复测):整机断电后 CC1101 立即恢复,重启 MCU 无用。**
断电后用同一份 flasher 重烧并复测:

```text
TXTEST x3            -> [sg] tx marcstate=0x13 (TX 正常)
capture 09:25:49 ACK -> stop pulses=34
replay  09:25:56     -> DONE replay pulses=34 freq=315.000 x3
capture 09:26:00 ACK -> stop pulses=13
10 轮 capture/stop   -> 10/10 成功,0 次超时
TXTEST(收尾)         -> marcstate=0x13
```

即:**不是软件确定性缺陷**(14 轮 capture/replay 复现不出),是模块侧的 SPI 锁死,
只有断开模块供电能清。仍然采取了两条工程措施:

1. `radioBringUp()` 的 VERSION 读失败时**自动重来 2 次**(重新 SRES,每轮 35 ms,
   仍然分 tick 不阻塞),失败才报错,并把错误文案改成
   `CC1101 NO RESPONSE (miso timeout) after 3 tries - power-cycle the board if it persists`
   ——把"静默变砖"变成"重试 + 明确指引"。
2. 触发条件仍未知;已知**不是** nRF24 引起的(跑完 `nrf.scanner` 后 TXTEST 依旧正常),
   也不是 SPI 事务未收尾(每次 CS 都拉高)。

**边界:subghz 仍然只算"能收能发",空中闭环(另一台设备解码到本次 replay)未复测。**

## Unverified

- 分类 chip 与徽标只在 1240×2772(1 台机型)看过布局;竖屏/小平板未测。
- 缺硬件徽标只在 `rfid.*`/`gps.*` 上验过;插卡后 SD 类工具(`subghz.saved`/`tools.sd_manager`)
  的 `cap_missing` → 可用切换未验(本机 SD 仍 Card Failed)。

## 结论

**客户端可用性:GO** —— 49 条工具按分类可筛、legacy/缺硬件诚实标注并禁用、STOP 始终可用;
13/13 回归通过。**未新增固件变更**(固件仍是 0.8.0-div.16)。

## div.17 交付记录(2026-12-13,上机)

| 项 | 值 |
|---|---|
| 版本 | `0.8.0-div.17`(code `5f4fa7c`,tag `v0.8.0-div.17` 已推) |
| 构建 | RAM **181,016/327,680 = 55.2%**、Flash **1,893,837/3,342,336 = 56.7%**、bin sha256 `83b91aa7c94c57d0f675a25bbf547a7c5a9f94dc6f2e30da7774e368cd1394d0` |
| 指纹 | 设备上线 `HELLO 0.8.0-div.17 build=5f4fa7c`(= 提交号) |
| 主机门 | host_test 0 failure、tools 头一致、8 MB 表、check_size 56.7% ≤70% |
| CI | run on `5f4fa7c` **success** |
| 上机 | `div_ble_check.py --soak 15`:**16 checks / 0 failed**;截图 `docs/evidence/img/div-accept-2026-12-13-d` |
| 射频 | capture → stop `pulses=34`;replay `pulses=34 freq=315.000 x3`;随后 10 轮 capture/stop 全通过;收尾 `TXTEST marcstate=0x13` |

**改动**

1. `div_svc_subghz.cpp::radioBringUp()`:VERSION 读失败自动重新 SRES 重试 2 次
   (仍分 tick,单次 tick 不阻塞),最终失败文案带 "power-cycle the board"。
2. `div-console.html`:未鉴权时拒绝下发命令并提示"先鉴权",HELLO 带 `pin_required`
   时把 PIN 卡直接打开(设备会回 `code=12 auth first`,不再让用户白点)。
3. danger 门控规则修正(见上):动作 danger 永远门控、工具 danger=2 全门控、
   工具 danger=1 不拦 benign 动作。

**仍未验证**:空口闭环(另一台设备解到本次 replay)、IR 发射、手表客户端、
MTU 23 分包、SD 卡(本机无卡,`f_mount failed: (3)` 为已知现象)。
