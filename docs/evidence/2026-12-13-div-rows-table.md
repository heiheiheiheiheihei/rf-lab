# DIV `rows` 表格快照(契约 §3.7.1,0.8.0-div.16,2026-12-13)

契约:[`../06-div-ui-contract.md`](../06-div-ui-contract.md) §3.7 / §3.7.1 / §4.5 · 计划
[`../02-plan.md`](../02-plan.md) §5.9.2 B6 · 前置:[`2026-12-13-div-phone-ble.md`](2026-12-13-div-phone-ble.md)

**问题**:`docs/06` §3.7 把 `rows` 标成"未实现",而 §4.5 又规定"表格行统一走 §3.7 `rows`"。
结果是设备**已经在内存里维护** AP/BLE/NRF/SD 行(`wifiRows()`/`bleRows()`/`nrfInfo()`/`sdRows()`,
TFT 专用面板用的就是它们),但手机端只能看到一行日志 `DONE wifi.scan … aps=16` ——
"操作逻辑不好用"的最大来源之一。这一版把这条通道补上。

## Build

```bash
~/.platformio/penv/bin/pio run -d firmware-div -e div      # [div-version] build=d9041d6
python3 firmware-div/scripts/check_size.py                 # 56.7% ≤ 70% OK
python3 firmware-div/scripts/div_flash.py flash-app ...    # verify_flash OK
```

| 项 | 值 |
|---|---|
| RAM | **181,016 / 327,680 = 55.2%** |
| Flash | **1,893,757 / 3,342,336 = 56.7%**(+676 B,只多了一组序列化分支) |
| app 镜像 | 1,894,128 B = 56.7% |
| `firmware.bin` sha256 | **`2ad98113b8967847ec727424a375072bbbddd1ea6e4eb1a4bea10987576d3357`** |
| 构建指纹 | `DIV_BUILD=d9041d6`,`DIV_UI=tft1` |

## Host

`./firmware-div/tools/div_host_test.sh` → 49 工具/`danger={0:21,2:16,1:12}`/`legacy=37`、
ASan/UBSan **0 failure**、信封 JSON 通过;`check_partitions.py` OK;`check_size.py` OK。

## 协议(契约 §3.7.1 新增)

```text
→ {"t":"get","v":1,"cseq":9,"what":"rows","tool":"wifi.scan","page":0,"page_size":8}
← {"t":"rows","v":1,"seq":41,"cseq":9,"tool":"wifi.scan","n":15,"page":0,"pages":2,
   "cols":["ssid","rssi","ch","auth"],
   "rows":[["Mark",-16,2,"WPA*"],["",-16,2,"WPA3*"],["501",-63,6,"WPA*"]]}
```

| 规则 | 说明 |
|---|---|
| 支持工具 | `wifi.scan`、`ble.scan`、`nrf.scanner`、`subghz.saved`、`tools.sd_manager`(即所有 `stream.k="table"` 的工具) |
| 列序 | 恒等于描述符 `stream.fields[].k`;客户端用 `cols` 交叉校验 |
| 分页 | `page_size` 1–8(MTU 23 下单行也要小),`n` 是**总行数** |
| 空数据 | `n=0, rows=[]`,不是错误 |
| 非表格工具 | `ack.code=5`(`BAD_PARAM`) |
| 触发 | 选中表格工具拉一次;**每次 `done`/`err` 后再拉一次** |
| `nrf.scanner` | 只列 `hits>0` 的信道(0–127) |

## Device(真机)

手机 realme RMX3706 / Android 16(MTU 255、itvl 7 ms)+ 板子 ESP32-S3。

```bash
python3 firmware-div/tools/div_ble_check.py --soak 30 \
        --screens docs/evidence/img/div-rows-2026-12-13
```

| # | 检查 | 结果 |
|---|---|---|
| 1–11 | 既有链路/工具/state/cmd/STOP(见上一份证据) | 全 PASS |
| 12 | `HELLO 0.8.0-div.16 build=d9041d6` | PASS |
| 13 | 表格有数据 | PASS `tr=16`(表头+15 行,`cap="15 行"`) |
| 14 | 列与描述符一致 | PASS `["ssid","rssi","ch","auth"]` |
| 15–17 | 30 s 长连:链路/无错/无残行 | PASS |

实际表格(截图 [`img/div-rows-2026-12-13/01-wifi-rows.png`](img/div-rows-2026-12-13/01-wifi-rows.png)):

| ssid | rssi | ch | auth |
|---|---|---|---|
| Mark | -16 | 2 | WPA* |
| (隐藏) | -16 | 2 | WPA3* |
| 501 | -63 | 6 | WPA* |
| TP-LINK_… | -70 | 1 | WPA* |
| … | … | … | … |
| 901 | -91 | 6 | WPA2 |

按 RSSI 降序(设备侧插入排序),`DONE wifi.scan … aps=15` 与表格行数 **一致**。

## 补测:另外两张表(同一会话,div.16)

`rows` 的另外两个非 SD 表格也在手机上跑通:

| 工具 | 结果 | 证据 |
|---|---|---|
| `ble.scan` | **32 行**、列 `name/rssi/mac`,如 `(unknown) -50 3F:7B:6D:EC:45:84`、`linp.switch.t2dbw4 -54 …`;`DONE … devices=32` 与行数一致 | 本节命令输出 |
| `nrf.scanner` | **30 个信道有 hits**、列 `ch/hits`,如 `1:2 2:2 3:1 4:1`;`DONE nrf.scanner start OK stop peak_ch=13 peak=3` | 本节命令输出 |

```text
PASS ble.scan  table: cap="32 行" tr=33 head=["name","rssi","mac"]
PASS nrf.scan  table: cap="30 行" tr=31 head=["ch","hits"]  peak_ch=13 peak=3
```

## 产物

| 文件 | 变更 |
|---|---|
| `firmware-div/src/div_services.cpp/.h` | `rowsJson(tool,page,pageSize,Json*,total)`:复用 TFT 面板同一批 getter,不建第二份数据 |
| `firmware-div/src/div_ble.cpp` | `get what=rows` 路由 + `jsonString()` 取值 + `sendRows()`(n/pages 先算,行 ≤8) |
| `android/.../assets/div-console.html` | `requestRows/onRowsPage/showTable`:选中与 done/err 后拉取,分页累加,渲染表格 + 行数 |
| `firmware-div/tools/div_ble_check.py` | 新增 2 条断言(表格有数据、列名一致) |
| `docs/06-div-ui-contract.md` | §3.7.1 定义 rows;§3.7 由"未实现"改为已实现 |

## Unverified

- `subghz.saved` / `tools.sd_manager` 两张表**未上机**:依赖 SD,本机仍 `Card Failed`(无卡)。
  `wifi.scan` / `ble.scan` / `nrf.scanner` 三张表已在手机上验过(见上)。
- MTU 23 下 rows 分页未复测(本次 255)。
- Watch、IR 发射、over-air replay 仍未验;公开 Release 仍 NO-GO(GPL 冲突)。

## 结论

**Device:GO** —— 手机端从"一行日志"升级为**真实表格**(15 行 AP,列与描述符一致,与 aps 计数吻合),
链路与长连无回归。**Build / Host:GO**。SD 相关表格仍受卡故障阻塞。
