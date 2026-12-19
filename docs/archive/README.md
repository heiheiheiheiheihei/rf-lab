# 归档路线(2026-12-19 起)

## 路线状态

| 路线 | 状态 | 落点 / 分支 | 说明 |
|---|---|---|---|
| **Flipper Zero 固件全量移植到 ESP32-DIV V2** | 🟢 **主路线(active)** | `hw/esp32div-flipper`;`firmware-flipper/`;`docs/09-ref-flipper-port.md`;`docs/02-plan.md` §5.10 | 唯一推进方向;新功能、测试、发布准备都走这里 |
| C3 固定码主线 + Web/Android/Watch/uConsole/官网 | 📦 **暂时归档** | `master`;`firmware/`、`android/`、`watch/`、`uconsole/`、`site/`、`web/`、`docs/00-mvp.md`、`docs/01-ui.md` 等 | 最后对外状态 0.7.2;0.7.3/0.8.0/0.9.0/1.0 计划暂停 |
| DIV Arduino/Web 三端分支(LEGACY) | 📦 **暂时归档** | `hw/esp32div`(`rf-lab-div` 工作树);`firmware-div/`、`docs/05-ref-esp32div.md`、`docs/06-div-ui-contract.md` | div.56 最后状态;保留作 LEGACY/回滚与原片恢复链路 |

## “归档”的含义

- **不删除**:分支、代码、文档、证据、备份与构建脚本全部保留;`master`/`hw/esp32div`
  可继续用于回滚、查历史证据与维护构建。
- **不推进**:不再为归档路线新增功能、不安排验证/发版任务、不把归档路线写成现役能力。
- **计划单一源**:主路线的未完成项与优先级只维护在
  [`docs/02-plan.md`](../02-plan.md) §5.10;交接见 [`docs/03-execution.md`](../03-execution.md);
  方案与硬件映射见 [`docs/09-ref-flipper-port.md`](../09-ref-flipper-port.md)。
- 历史 C3 交接页已存档为 [`2026-12-19-c3-execution.md`](2026-12-19-c3-execution.md)。

## 需要恢复某条归档路线时

1. 先明确告知用户/更新 `docs/02-plan.md` 的路线状态,把对应计划从归档恢复；
2. 切到对应分支/worktree(`master` 或 `hw/esp32div`)操作,不要把归档路线的需求带进
   `hw/esp32div-flipper`;
3. 归档期间的历史证据不修改(新结果写新文件)。
