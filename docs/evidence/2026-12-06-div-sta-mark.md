# 2026-12-06 · DIV 接入 Mark 局域网 + host 实测

版本 **0.8.0-div.12** · code commit `7264356` · `hello.build=7264356` · `ui=d8c61b45`
DIV `/dev/ttyUSB0`;host 有线 `enp1s0 192.168.5.237`,同一个 Mark LAN。

## 1. 结果(host 通过局域网测 DIV)

```
DIV  NET JOIN Mark *** → ip=192.168.5.145 rssi=-22
host ping 192.168.5.145 → 3/3, rtt 55..99 ms
GET /api/state  200   666 B   0.021 s
GET /api/hello  200 12,415 B  0.808 s   (49 tools)
GET /api/tools  200 18,441 B  0.273 s   (49 items)
GET /          200 50,162 B  0.634 s   (gzip)
POST /api/cmd  stop → {"t":"ack",...,"accepted":0}
GET /api/sse   3 s → hello + state frames
```

全程 ping 不掉线。原始记录:[`2026-12-06-div-sta-mark/host-test.log`](2026-12-06-div-sta-mark/host-test.log)。

## 2. 这一轮修掉的稳定性问题

| 现象 | 根因 | 修复 |
|---|---|---|
| 传输 ~3.5 KB 后 ping 死、HTTP 不再接受连接 | 从 loop 直接调 `lwip_send(MSG_DONTWAIT)` 绕过了 Arduino 的 socket 锁,STA 链路被卡死 | `sockWrite()` 改用 `WiFiClient::write()`(4 KB 分片,client timeout 500 ms) |
| `/api/tools` 12.9 s | 每个描述符单独一个 chunk(49 次小写),每次 ~40 ms Wi-Fi 往返 | 描述符攒进 4 KB 批量写,降到 **0.27 s** |
| 页面 50 KB 被截断 | 单次写预算 50 ms;后改分 tick 流式(div.11),预算提到 4 KB/500 ms | **0.63 s** 完整下发 |
| 启动 AP+STA 时大流量易掉线 | AP+STA 共存 | 有凭证时 **STA-first**(不启 AP);`NET JOIN` 仍先 AP+STA 方便配置 |

## 3. 凭证持久化现状(重要)

`/divnet.txt` 存 SD。本次反复烧写/射频操作后 SD 出现
`sdCommand(): Card Failed! cmd: 0x00` / `f_mount failed (3)`,启动时读不到凭证,
`NET JOIN` 只能 **RAM only**。所以:

- 当前 DIV 已连 Mark,但**重启后可能回到 AP-only**;
- SD 恢复挂载后重新 `NET JOIN Mark` 即可写回 `/divnet.txt`;
- 这是 SD/卡座层面的问题,不是 STA 逻辑。

## 4. Build / Device

| 项 | 值 |
|---|---|
| RAM | 187,712 / 327,680 = **57.3%** |
| Flash / bin | 1,967,397 / 3,342,336 = **58.9%**;bin 1,967,760 B,sha256 `c87f2a594794730afeda6aeabd375e723caf1b3b36991947cda6f37871c6b690` |
| HTTP 回归 | `div_device_check --out …/2026-12-06-div-mvp1-l`:**0 failures,13 快照**(AP-only 下跑;SD 报错但检查通过) |
| 当前状态 | DIV 已连 Mark `192.168.5.145`;C3 原厂镜像 |

## 5. 未验证

- 长时间/大文件持续传输(本轮只测了 page 50 KB、hello/tools);
- 手机浏览器实际打开 Mark LAN 的页面;
- SD 卡座故障的根因(接触/供电)与持久化恢复;
- WiFi 弱信号/漫游。
