# 2026-12-06 · STA 掉线根因:BLE 共存(0.8.0-div.13)

版本 **0.8.0-div.13** · code commit `0980667` · `ui=d8c61b45`
DIV `/dev/ttyUSB0`;host 有线 `192.168.5.237`,Mark LAN。

## 1. 根因

前面反复出现的“传几 KB 后 ping 死、HTTP 不再响应”不是 HTTP 代码问题:
**BLE 协议栈与 STA 链路共存**,在本机持续 WiFi 发送时会拖死 STA 链路。
证据:同样的固件、同样的 host 请求,只要在 STA 模式下**不初始化 BLE 栈**并
`WiFi.setSleep(false)`,连续三轮全量请求都稳定;保留 BLE 栈时第一轮 `hello` 就把链路打死。

## 2. 修复

| 项 | 说明 |
|---|---|
| STA 模式 | 有凭证时**不初始化 NimBLE 栈**,`WiFi.setSleep(false)`;BLE 控制台在 STA 模式下关闭 |
| AP 模式 | 无凭证时行为不变:AP + BLE 控制台 |
| 广播 | STA 连接期间暂停 BLE 广播(即使栈存在也不抢 RF) |
| HTTP 缓冲 | `state/rows/tools` 改静态缓冲,响应路径不再 malloc |
| 串口/日志 | 启动打印 `STA mode: BLE stack not initialised` |

代价:**STA 模式没有 BLE 控制通道**;需要 BLE 时清除凭证回 AP 模式(后续可做成可配置)。

## 3. 实测(Mark LAN,host 有线,连续 3 轮)

| 请求 | 结果 | 大小 | 耗时 |
|---|---|---|---|
| ping | 3 轮全程 0% 丢包 | — | 15–30 ms |
| `/api/state` | 200 | 624–663 B | **0.016–0.026 s** |
| `/api/hello` | 200 | 12,412 B(49 tools) | **0.38–0.41 s** |
| `/api/tools` | 200 | 18,439 B | **0.08–0.10 s** |
| `/` | 200 | 50,162 B gzip | **0.42–0.49 s** |
| `POST /api/cmd` | 202 + ack | — | ms 级 |

原始记录:[`2026-12-06-div-sta-ble-coex/`](2026-12-06-div-sta-ble-coex/) 待补(本轮命令输出见对话与 host-test)。

## 4. 与 Phase 1 的关系

Phase 1(HTTP 独立任务)之前失败的直接原因是链路本身在 BLE 共存下会死,
不全是任务/锁的问题。现在 STA 链路已稳定,单 loop 指标已达
`state 16 ms / hello 0.41 s / tools 0.09 s / page 0.49 s`,
**Phase 1 暂不重启**;若以后要做,前置仍是状态/事件锁、socket 单写者、静态缓冲
(静态缓冲已在 div.13 落地)。

## 5. Build / Device

| 项 | 值 |
|---|---|
| RAM | **199,488 / 327,680 = 60.9%**(静态缓冲 +11.5 KB) |
| Flash / bin | 1,967,613 / 3,342,336 = **58.9%**;bin 1,967,984 B,sha256 `bdc1ed6c07f61eae215f7277f3ce75c3e1032e821cb263c8d1042636ecfdaee5` |
| HTTP 回归 | `div_device_check --out …/2026-12-06-div-mvp1-m`:**0 failures,13 快照** |
| 当前状态 | DIV 连 Mark `192.168.5.145`,STA 模式、BLE 关闭;C3 原厂镜像 |

## 6. 未验证

- STA + BLE 真正共存(需要改 RF 共存参数或分时,不是本轮范围);
- 清除凭证时 SD 写失败会保留旧 `/divnet.txt`(本轮 clear 返回 ok 但重启后仍连 Mark);
- 手机浏览器实测、弱信号漫游。
