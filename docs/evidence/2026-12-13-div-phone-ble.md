# DIV 手机 BLE 上机验收(B3,0.8.0-div.15,2026-12-13)

契约:[`../06-div-ui-contract.md`](../06-div-ui-contract.md) v2.0 §3.11 · 计划
[`../02-plan.md`](../02-plan.md) §5.9.2 B3 · 前一版交付:[`2026-12-13-div-delivery.md`](2026-12-13-div-delivery.md)

**这一轮第一次让"真手机 × 真板子"跑完整链路**,结果是 **先崩后修**:第一轮暴露 3 个真实缺陷
(板端 BLE 发送丢包、客户端写失败丢队列、危险动作只看动作级 danger),修完重测 **14/14 通过 + 120 s 长连**。
截图在 [`img/div-phone-2026-12-13/`](img/div-phone-2026-12-13/)。

## 环境

| 项 | 值 |
|---|---|
| 板子 | ESP32-DIV V2,ESP32-S3,16 MB,MAC `80:45:6b:43:c1:e4`(BLE `…:C1:E5`) |
| 手机 | realme RMX3706(GT Neo5),**Android 16 / SDK 36**,USB 调试 |
| 客户端 | debug APK(`dev.rflab.terminal`),WebView `div-console.html` |
| 驱动方式 | `firmware-div/tools/div_ble_check.py`(Chrome DevTools Protocol 驱动真机 WebView,不用主机 BLE 模拟) |
| 链路 | MTU **255**,连接间隔 **7 ms**,BLE 广播名 `RF-Lab-DIV` |

## Build(div.15,首次上机时工作区未提交)

```bash
~/.platformio/penv/bin/pio run -d firmware-div -e div      # SUCCESS
python3 firmware-div/scripts/check_size.py                 # 56.6% ≤ 70% OK
```

- RAM **181,016 / 327,680 = 55.2%**(div.14 为 52.7%,+8.2 KB 发送环)
- Flash **1,892,481 / 3,342,336 = 56.6%**;app 1,892,848 B
- `firmware.bin` sha256 `ee863fb439dae0be4c256f3c9569a8970d8f97ec00cd25137c413bbe7577ddbb`
  (工作区含未提交改动,故 `DIV_BUILD=af02bf4+dirty`)
- 烧录:`div_flash.py flash-app` → 备份 sha256 校验 → write/erase otadata/**verify_flash OK**
- 启动:`[div] version=0.8.0-div.15`、`[ble] console service up, name=RF-Lab-DIV heap=102268`

## Host

`./firmware-div/tools/div_host_test.sh` → 49 工具/`danger={0:21,2:16,1:12}`/`legacy=37`/desc 19,013 B、
`div_tools.h`+`ui_tokens.h` 一致、ASan/UBSan **0 failure**、信封 JSON 通过;
`check_partitions.py` 8 MB 表 OK;`check_size.py` OK。

## 第一轮:3 个真实缺陷(全部已修)

### B-1 板端发送丢包 → `tools` 分页卡死(最严重)

| 现象 | 数据 |
|---|---|
| 手机点鉴权后工具列表停在 **12 个**,刷新/重连也停在 **24 个** | `toolsMsg=12 个工具` / `listed=24` |
| 页面上出现**被截断的 JSON 残行** | 日志 6 条 `<< {"t":"tool",…"danger` |
| 定量复现(每页 12 条,连发 6 次) | 每次 **7 条正常 + 1 条残行**,期望 12 条,稳定复现 |
| 换成 `page_size=6/4/2/1` | **全部到达、0 残行** |

**根因**:`div_ble.cpp::sendLine()` 连续 `notify()` 之间只 `delay(2 ms)`,NimBLE 的 msys 缓冲池被打空;
NimBLE-Arduino 1.4.2 的 `notify()` 返回 `void`,**失败是静默丢包**。丢掉的块让整行解析失败,
`{"t":"tools",page,pages}` 头行一旦丢失,客户端就认为只有 1 页 → 停在第一页。

**修法**:完整行先进 8 KB 发送环,`divrt::tick()` 里按 `min(MTU-3,244)` 分片排空,一次 tick 最多 4 片,
`os_msys_num_free() < 2` 时停手;环满丢弃并计入 `BLE INFO` 的 `drop=`。**去掉了所有 `delay()`**,
tick 恢复非阻塞(契约 §3.5)。

**效果**:同一个 12 条一页 → **12/12、0 残行**;49 条描述符 **0.8–1.5 s 到齐**。

### B-2 客户端一次写失败就丢整个队列,并把控制台锁进 ERROR

| 现象 | 数据 |
|---|---|
| 连接后 1 s 出现 `ERR BLE write failed: 17` | Android GATT 状态 17 |
| 之后链路上什么都没发,页面显示 `ERROR`,工具永久停在 24 | 设备侧仍 `conn=1`(链路是活的) |

**根因**:`BleClient.onCharacteristicWrite()` 失败分支 `writes.clear()` 丢掉整个待发队列,那一次
分页请求(第 3 页)从此消失;同时把页面状态钉在 `ERROR`。

**修法**:单次写失败**重发同一分片**(最多 3 次、间隔 80 ms),只发 `warn` 不锁 ERROR;页面收到
`warn` 只记一行并把状态恢复成 `CONNECTED/ONLINE`。重测期间日志里出现过
`WARN write retry 1 status=17`,**重试后请求照常完成**,分页没有再卡。

### B-3 危险动作只看动作级 `danger`,工具级 `danger=2` 直接外发

| 现象 | 数据 |
|---|---|
| 点 `subghz.jammer`(工具 `danger=2`,`open` 动作 `danger=0`)未勾 ARM 就直接发出 | 设备回 `code=16`(**UNSUPPORTED**:该工具仍是 legacy,没有命令桥;不是 danger 拒绝) |
| 页面**没有**确认框 | `#ask` 未展开 |

**修法**:页面按 `max(动作 danger, 工具 danger)` 判断,`>=1` 必须勾 ARM 且弹 `ARM=1, confirm=<action>`
确认框。设备侧的门是另一套码,2026-12-13 单独探过(原生 `subghz.replay`):
无 `arm` → `code=8`(NOT_ARMED),只 `arm` → `code=9`(DANGER_CONFIRM),`arm`+`confirm` →
`code=5`(缺 `profile` 参数);legacy 工具(`subghz.jammer open`)→ `code=16`(UNSUPPORTED);
未知动作 → `code=4`。**注意:`code=16` 是"没桥接",不能当成 danger 门控证据。**

**重测**:未勾 ARM → 只记录 `危险动作:先勾选 ARM`、**未外发**;勾 ARM → 弹出确认框(正文
`ARM=1, confirm=open`),取消后**未外发**。

## 第二轮:修复后验收(14/14)

```bash
python3 firmware-div/tools/div_ble_check.py --soak 120 \
        --screens docs/evidence/img/div-phone-2026-12-13
```

| # | 检查 | 结果 |
|---|---|---|
| 1 | 控制台页面加载 | PASS |
| 2 | 扫描发现 `RF-Lab-DIV` | PASS(`-42 dBm`) |
| 3 | 连接 + `hello` | PASS(`HELLO 0.8.0-div.15 build=af02bf4+dirty`) |
| 4 | `hello` 报 49 工具 | PASS(`0.8.0-div.15 // 49 TOOLS`) |
| 5 | PIN `1234` 鉴权 → `ONLINE` | PASS |
| 6 | 工具分页到 49 | PASS(**0.8 s**) |
| 7 | 无残行/损坏行 | PASS(`corrupt=0`) |
| 8 | `state` 1 Hz | PASS(`idle // idle // heap 121192 B`) |
| 9 | `wifi.scan` 命令 ack | PASS(`ACK 6 code=0`) |
| 10 | 运行中 STOP → `DONE` | PASS(`DONE wifi.scan scan OK scan aps=8 ch=1 stopped`) |
| 11 | 空闲再 STOP(幂等) | PASS(`ACK code=0`) |
| 12 | 120 s 长连:链路保持 | PASS(全程 `ONLINE`) |
| 13 | 120 s 长连:无传输错误 | PASS(delta=0) |
| 14 | 120 s 长连:无残行 | PASS(`corrupt=0`) |

补充证据(同一次会话):

- 错误 PIN 连续 4 次 → 每次 `AUTH 失败 code=13`,第 5 次未驱动(脚本每轮重连),**`5 次断连`未复测**。
- 真实 AP 数据:`DONE wifi.scan … aps=13`、`aps=16`(两次完整扫描)。
- 危险动作门控:见 B-3 重测。

## 提交后干净构建复跑(交付版)

首次上机用的是未提交工作区(`af02bf4+dirty`)。修复合入 `3081e3a` 后**重新构建、重烧、重跑**:

```bash
~/.platformio/penv/bin/pio run -d firmware-div -e div   # [div-version] build=3081e3a
python3 firmware-div/scripts/div_flash.py flash-app ... # verify_flash OK
python3 firmware-div/tools/div_ble_check.py --soak 60 \
        --screens docs/evidence/img/div-phone-2026-12-13-clean
```

- RAM **181,016 / 327,680 = 55.2%**;Flash **1,892,481 / 3,342,336 = 56.6%**;app 1,892,848 B
- `firmware.bin` sha256 **`2d56d9b2c9e2bf985ad1907f96cee63fefa19b4bef3d63d133e48b1a63bada95`**
  (`DIV_BUILD=3081e3a`,工作区干净)
- 结果 **14/14 + 60 s 长连全绿**:`HELLO 0.8.0-div.15 build=3081e3a`、49 工具 **1.0 s**、
  `wifi.scan aps=6`(1 s 后 STOP)、`corrupt=0`、`ERR delta=0`

### 客户端 UI 小修(仅 APK,不影响固件 tag)

首轮截图暴露头部排版:`fw` 徽标被挤成 4 行并叠到"扫描"按钮上。改成
`header{flex-wrap:wrap}` + `#fw{flex:1 1 100%;order:9}` 后,版本行独占一行
(截图 [`img/div-phone-2026-12-13-final/04-tools.png`](img/div-phone-2026-12-13-final/04-tools.png))。
同一次复跑里日志出现 `WARN write retry 1 status=17`,**重试后会话保持 ONLINE、49 工具照常**,
等于把 B-2 的修复在真机上又验了一次。

## 产物

| 文件 | 说明 |
|---|---|
| `firmware-div/src/div_ble.cpp` / `div_ble.h` / `div_debug.cpp` | 发送环 + msys 门控 + `BLE INFO` 增 `itvl/q/drop` |
| `android/.../BleClient.java` / `MainActivity.java` | 写失败重发 + `warn` 通道 |
| `android/.../assets/div-console.html` | `warn` 处理 + 工具级 danger 门控 |
| `firmware-div/tools/div_ble_check.py` | 真机验收脚本(可重跑,零第三方依赖) |
| `docs/06-div-ui-contract.md` §3.11 | 发流控与客户端重发要求写进契约 |

## Unverified

- **Watch(B4)真机未验**:OPPO Watch 2 未连。
- **MTU 23 路径**:本次手机协商 255,低 MTU 分片只在 div.7 用 C3 验过,未在手机上复测。
- **5 次错 PIN 断连**:本轮只到 4 次。
- 长连只到 120 s(此前 3 min 也通过,但未做小时级)。
- IR 发射、over-air replay、RFID/GPS(无硬件)仍未验。
- 公开 Release 仍 **NO-GO**:RF24 GPL-2.0-only × arduinoFFT GPL-3.0 未解。

## 结论

**Device(B3 手机侧):GO** —— 真手机完整链路 `扫描→连接→PIN→49 工具→state→cmd→STOP` 全通过,
`tools` 页面向量化后 0 残行,120 s 长连无错误。
**Build / Host:GO**(56.6% 镜像、主机门禁全绿)。
**B4(Watch)与公开 Release:NO-GO / 未验**。
