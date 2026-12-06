# 2026-12-06 · Phase 1(HTTP 独立任务)试验记录 —— 未合入

结论:**试验失败,已回退**。保留在分支 `experiment/http-task`(commit `e84e0ec`),
主分支继续用 **v0.8.0-div.12 单 loop**,设备已重刷并复测正常。

## 1. 试了什么

- 新建 core 0 任务 `div-net`(栈 8 KB,优先级 3),独占 `divhttp::tick()`;
- shell loop 不再调用 `divhttp::tick()`,只调用 `divhttp::shellPump()`;
- `/api/cmd` 不再在 HTTP 任务里 dispatch:
  `PendingCmd` 队列 → shell 任务 `divsvc::dispatch()` → `CmdAck` 队列 → HTTP 任务写响应;
- `div_debug` 的 HTTP 探针不再驱动 `divhttp::tick()`;
- 5 s 未回 ack 由 HTTP 任务回 504。

## 2. 实测(Mark LAN,host 有线)

| 请求 | 单 loop(div.12) | Phase 1 试验 |
|---|---|---|
| `/api/state` | 0.012 s / 624 B | **5.2 s / 622 B** |
| `/api/hello` | 3.56 s / 12,412 B | **0 字节 + 超时** |
| `/api/tools` | 1.32 s / 18,439 B | 超时,随后服务不再接受连接 |
| `/` | 0.61 s / 50,162 B | 超时 |
| `/api/cmd` | ack 正常 | 无响应 |
| ping | 正常 | 传输后 **ping 死** |

更早一版还出现 `{"error":"oom"}`(serveState 的 2 KB malloc 在 net 任务里失败)。

## 3. 根因判断(未完全定位)

1. `divcore::state()` / 事件环由 shell 写、HTTP 任务读,**没有任何锁**;
2. 两个任务同时碰 TCP socket / WiFiClient,写路径互相干扰;
3. 双任务并发 malloc 让本已紧张的 heap(~30 KB)碎片化,2 KB 分配失败;
4. 任务优先级/核分配(core 0 与 WiFi/BLE 栈同核)需要重调。

## 4. 回退与复测

- `git checkout hw/esp32div`(v0.8.0-div.12),重编、重刷;
- Mark LAN 复测:`state 0.012 s`、`hello 12,412 B / 3.56 s`、
  `tools 18,439 B / 1.32 s`、`/ 50,162 B / 0.61 s`、`POST /api/cmd` ack、ping 正常。

## 5. 下一步(若继续 Phase 1)

先做三件事,再谈拆任务:

1. `divrt` 状态/事件加互斥 + HTTP 侧快照,不在流式响应期间持锁;
2. socket 只允许一个任务写(单一 I/O 任务或消息队列输出);
3. 用静态缓冲替代响应内 malloc,并给任务栈/水位/看门狗加验收。

在 30 KB heap、无 PSRAM 的 DIV 上,这三项不做就直接拆任务,风险大于收益。
