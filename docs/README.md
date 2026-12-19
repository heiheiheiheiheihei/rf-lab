# RF-Lab 文档索引

> **路线状态(2026-12-19 起)**:主路线 = Flipper Zero 固件全量移植到 ESP32-DIV V2,先读
> [`09-ref-flipper-port.md`](09-ref-flipper-port.md)、[`02-plan.md`](02-plan.md) §5.10、
> [`03-execution.md`](03-execution.md)、[`../firmware-flipper/README.md`](../firmware-flipper/README.md)。
> C3 固定码主线(Web/Android/Watch/uConsole/官网)与 DIV Arduino/Web 分支暂时归档,
> 归档清单见 [`archive/README.md`](archive/README.md);下表旧规格/参考文档保留作归档参考。

| 文档 | 内容 |
|---|---|
| [`00-mvp.md`](00-mvp.md) | ✅ **射频/命令唯一规格**:目标、硬件决策与代价、供电/电平、模块协议、固件行为、射频验收 |
| [`01-ui.md`](01-ui.md) | ✅ **跨平台 UI 规格**:Web/HTTP+SSE、BLE GATT、Android、uConsole TUI、官网同源视觉(§5.1)、交互终端(§5.2)、硬件效果图(§5.3)、码库 v2(§5.4)、一键固件更新规划(§3.4.1)、安全边界与 UI 验收 |
| [`02-plan.md`](02-plan.md) | ✅ **测试债务 + 版本计划(计划单一源)**:§5.10 主路线 Flipper Zero 移植队列;§0–§5.9 为归档路线历史计划(0.7.x/0.8.0/DIV) |
| [`03-execution.md`](03-execution.md) | ✅ **薄交接页**:锁定决策、当前队列、新会话启动提示、禁止事项;不维护状态,状态以 `02-plan.md` 为准 |
| [`04-ref-mynova.md`](04-ref-mynova.md) | 📎 **外部参考台账**:MYNOVA RFC V2 的 CC1101/RAW/.sub/HA/打包/测试 seam 可复用事实与许可边界;**不是规格也不是计划**,冲突以 00/01/02 为准 |
| [`05-ref-esp32div.md`](05-ref-esp32div.md) | 📎 **硬件分支方案**:ESP32-DIV V2.0 作为 RF-Lab 的 `hw/esp32div` 硬件分支;C3 主线与原方案保留;A++ 全量三端方案(TFT 重皮 + 工具描述符/通用面板 + BLE 控制 + 高频专用面板,Web/Android/Watch;不做远程镜像)、R1–R11 路线与许可/授权边界;**调研稿,非规格非计划** |
| [`07-ref-flipper.md`](07-ref-flipper.md) | 📎 **外部参考台账(Flipper Zero)**:`hw/esp32div` 引入 36 个静态 Sub-GHz 协议、`.sub` Key/RAW、兼容层与许可决定;**不是规格也不是计划** |
| [`09-ref-flipper-port.md`](09-ref-flipper-port.md) | 🟢 **主路线 · Flipper 固件全量移植方案(DIV)**:以 Flipper32 为基座新增 `esp32div` board target;硬件映射、M0 脚手架(`firmware-flipper/`)、M1–M5 门禁与许可;实施台账(计划口径以 02-plan §5.10 为准) |
| [`archive/README.md`](archive/README.md) | 📦 **归档路线清单**:C3 固定码主线与 DIV Arduino/Web 分支的范围、保留内容与恢复方式 |
| [`06-div-ui-contract.md`](06-div-ui-contract.md) | ✅ **DIV UI 契约(R3,草案 v1 待评审)**:`hello.target="div"`、caps 实测矩阵(2026-12-05)、`hello/state/event/cmd/ack`、工具描述符 schema(V1–V12 + JSON Schema)、49 工具验收、版本/兼容/安全与未决项;**只写规格,不含桥接/TFT 外壳实现** |
| [`adr/`](adr/README.md) | 🧭 **架构决策记录**:ADR-001 射频 HAL/CC1101 接入边界(干净室规则)、ADR-003 码库/RAW 存储;每篇只回答「为什么这样定」,状态与索引见 [`adr/README.md`](adr/README.md) |
| [`evidence/`](evidence/) | 现场证据:串口/波特率、0.4–0.6 上机、0.7.1 码库、0.7.2 Release/设备 OTA、BLE/手表、2026-11-24 radio HAL;索引见 [`evidence/README.md`](evidence/README.md) |
| [`../hardware/README.md`](../hardware/README.md) | 接线 JSON/生成图、引脚、上电检查表、风险 |
| [`../firmware/README.md`](../firmware/README.md) | 构建、烧录、排障、未验证清单 |
| [`../android/README.md`](../android/README.md) | Android APK 构建、权限、BLE 桥、未验证项 |
| [`../uconsole/README.md`](../uconsole/README.md) | uConsole 安装、键位、`Ctrl+Alt+R` 绑定 |
| [`../site/README.md`](../site/README.md) | 官网/配装台:页面结构、价格、交互终端 demo、现役/路线图边界、发布说明 |

`02-plan.md` 是**测试债务与版本计划的唯一所有者**;新增测试项先加到那里,再改组件 README。
`03-execution.md` 只是薄交接页,不维护状态。
其余新文档要么并入上面某一处,要么不加。`04-ref-mynova.md` 与 `adr/` 单独登记,是因为
「外部参考」与「架构决策」没有别的所有者:前者只记录上游事实与复用判断,后者只回答「为什么这样定」,
都不复述规则。**证据只增不改**:新结论写新文件,旧文件保留原值。
