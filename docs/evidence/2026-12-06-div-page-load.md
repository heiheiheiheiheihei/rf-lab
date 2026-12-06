# 2026-12-06 · Web 页面加载修复

版本 **0.8.0-div.11** · code commit `d0a5492` · `hello.build=d0a5492` · `ui=d8c61b45`

## 1. 问题

控制台页是 **50 KB gzip**(`Content-Encoding: gzip`,Content-Length 50162),旧实现用一次
`sockWrite(..., kWriteBudgetMs=50)` 发完。Wi-Fi 下 50 ms 远不够,连接在
**5578 / 50162 B** 被截断(实测:C3 HTTP 客户端拿到 `len=5578`)。

截断的 HTML 会让浏览器等待/重试,表现就是“打开 web 页面非常慢”,甚至白屏/半页。

## 2. 修复

| 改动 | 说明 |
|---|---|
| 分 tick 流式发页 | `ReqSlot.state=2`,每 tick 发 8 KB(100 ms 预算),发完关闭;不再一次阻塞/截断 |
| 缓存头 | 页面响应 `Cache-Control: max-age=300`;`sendHead()` 在调用方自带 Cache-Control 时不再强制 `no-store` |
| 大块 | 2 KB/60 ms 仍偏慢(实测 622 ms),改 8 KB/100 ms 后同一链路 **50162 B / 622 ms** |

验证:

```
GET / → 200
Content-Encoding: gzip
Content-Length: 50162
Cache-Control: max-age=300
C3 HTTP 客户端:len=50162 ms=622(修复前 len=5578)
```

页面 gzip 大小仍是 50 KB;按 622 ms 的首屏传输,加上随后 `/api/hello`(约 12 KB)与
`/api/tools`(约 19 KB),首次打开应在 1 s 量级;5 分钟内重复打开走浏览器缓存。

## 3. 一个验收注意点

把 STA 凭证指向一个已不存在的 AP 时,`div_device_check` 的 `wifi.scan` 曾返回
`done ok=0`(STA 正在后台重连)。清掉凭证(AP-only)后同一套验收 **0 failures / 13 快照**。
也就是说:**上机验收前要么保证 STA 目标 AP 可达,要么先 `POST /api/wifi/clear`**。

## 4. Build / Device

| 项 | 值 |
|---|---|
| RAM | 187,712 / 327,680 = **57.3%** |
| Flash / bin | 1,967,261 / 3,342,336 = **58.9%**;bin 1,967,632 B,sha256 `a453eeffe9a1d4da7e05361e7c53110e50313a9938ae4e8b59daaff12721de74` |
| UI | `d8c61b45` |
| HTTP 回归 | `div_device_check --out …/2026-12-06-div-mvp1-k`:**0 failures,13 快照**,heap 31,808 |
| 设备状态 | DIV 运行 0.8.0-div.11,已 `CLEAR` 回 AP-only;C3 原厂镜像 |

## 5. 未验证

- 手机/桌面浏览器真实首屏时间与缓存命中(本机无 Wi-Fi 网卡,用 C3 作客户端测量);
- 更弱的信号/更拥塞信道下的页面耗时;
- 页面进一步瘦身(当前嵌入的是完整 web app,50 KB gzip)未做。
