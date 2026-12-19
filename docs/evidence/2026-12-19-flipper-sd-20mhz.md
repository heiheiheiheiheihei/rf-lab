# 2026-12-19 · Flipper 移植:SD 卡时钟 1 MHz → 20 MHz

关联:[`../09-ref-flipper-port.md`](../09-ref-flipper-port.md) ·
[`../../firmware-flipper/README.md`](../../firmware-flipper/README.md) ·
[`2026-12-19-flipper-rf-c3-mutual.md`](2026-12-19-flipper-rf-c3-mutual.md)(20 MHz 下 RF 回归)

状态:**Device PASS**(20 MHz 挂载/读写/多次重启/Sub-GHz 回归通过)

## 改动

`firmware-flipper/overlay/components/furi_hal/boards/board_esp32div.h`:

```c
#define BOARD_SD_SPI_FREQ_KHZ   20000   /* 原 1000 */
```

- 旧值 1000 kHz 来自 R1 硬件 bring-up 时的 stock/Arduino 实测(4 MHz 挂载失败,
  2026-12-05);Flipper 移植使用 ESP-IDF SDSPI,初始化后按 `host.max_freq_khz`
  切到目标时钟,与 stock Arduino 驱动不同。
- 20 MHz 是 IDF `SDMMC_FREQ_DEFAULT`(SPI 默认速度上限);超过 20 MHz 时 IDF 会尝试
  CMD6 HS 模式,不适合 SPI 模式,故取 20 MHz。
- 不需要改上游 patch(`furi_hal_sd.c` 已支持 `BOARD_SD_SPI_FREQ_KHZ` 覆盖);
  `0001-esp32div-board.patch` 未变。

## 启动日志(20 MHz)

```text
I (2104) FuriHalSd: SDSPI config: host=2 cs=10 cd=-1 wp=-1 int=-1 target_freq_khz=20000
I (2341) FuriHalSd: SD clock: requested=20000 kHz actual=20000 kHz (card max=20000 kHz) err=ESP_OK
Name: SC16G
Type: SDHC
Speed: 20.00 MHz (limit: 20.00 MHz)
1598 [I][StorageExt] card mounted
I (3157) Main: All services started, entering background...
```

卡:SC16G 16 GB SDHC。4 MHz 与 20 MHz 均实测可挂载(说明 stock 4 MHz 失败不是
本卡/本板在 IDF SDSPI 下的限制)。

## 吞吐对比(主机经原生 USB RPC 读取/写入,含 CDC/protobuf 开销)

同一测试脚本分别跑 1 MHz / 4 MHz / 20 MHz:

| 操作 | 1 MHz(原) | 4 MHz | 20 MHz |
|---|---|---|---|
| 读 `/ext/infrared/assets/ac.ir`(321,081 B) | 5.593 s / **56.1 KiB/s** | 3.372 s / 93.0 KiB/s | 2.686 s / **116.7 KiB/s** (复测 2.684–2.764 s,113.4–116.8 KiB/s) |
| 读 16 KB 文件 | 0.301 s / 53.1 KiB/s | 0.166 s / 96.2 KiB/s | 0.130 s / **122.8 KiB/s** |
| 写 16 KB 文件 | 0.314 s | 0.169 s | **0.126 s** |
| 写 4 KB + 回读 | 0.406 s + 0.111 s | 0.130 s + 0.053 s | **0.104 s + 0.048 s**(内容一致) |
| 列 `/ext/subghz`(149 项) | 0.208 s | 0.124 s | **0.110 s** |
| 读 195 B 小文件 | 0.197 s | 0.118 s | **0.034 s** |

- 20 MHz 相对 1 MHz:大文件读 **+108%**(2.08×),16 KB 读 **+131%**(2.31×),
  小文件读延迟降到约 1/5.8。
- 20 MHz 端到端仍受 RPC/USB 每帧 512 B 协议吞吐限制(约 120 KiB/s);SD 总线本身
  已确认以 20 MHz 实际时钟运行(`actual=20000 kHz`),本地 FatFs/文件浏览器/动画
  加载还可受益于更高总线时钟。
- 测试后已删除 `/ext/sd_bench.bin`、`/ext/sd_stress.bin`。

## 稳定性验证(20 MHz)

- **重启**:通过 CP2102 硬复位 3 次,3/3 在 ~2.3 s 报
  `actual=20000 kHz (card max=20000 kHz)` 并 `card mounted`;启动到
  `All services started` ~3.07–3.16 s,无 panic。
- **读一致性**:`ac.ir` 连续读 3 次,sha256 一致(`ddee365847da` 前缀);
  5 次列目录均 149 项。
- **写读一致性**:10 轮随机 16 KB `storage_write` + `storage_read` 回读,
  **10/10 字节一致**(总计 3.31 s);4 KB 同样一致。
- **RF 回归**:20 MHz SDK 配置下用 C3 发 433.92/315 两组 Princeton 码,
  DIV `Sub-GHz → Read` 仍解出 `Key 0x00155530`(433.92)与
  `Key 0x000F0F0F`(315)(详见 [`2026-12-19-flipper-rf-c3-mutual.md`](2026-12-19-flipper-rf-c3-mutual.md) 的同类用例)。

## 产物

- `furi_esp32.bin` **2,611,904 B(0x27DAC0,41.95%)**,sha256
  `3e47e4753431e73f44c1d04fef4e0dbf1d708dffbaed369598c332aded436d37`
  (`~/DSH/Dev/div-flipper-artifacts/SHA256SUMS` 已更新;已烧录 `0x10000`)。
- Host tests 16 OK;`apply.sh` 在 pin checkout 上应用通过。
- 未改 `furi_hal_sd.c` / patch;只改 board overlay 头文件。

## 未覆盖 / 备注

- 其它品牌/容量 SD 卡未测;若某卡在 20 MHz 失败,可下调
  `BOARD_SD_SPI_FREQ_KHZ` 或启用 `BOARD_SD_RECOVERY` 降速重试(当前未启用)。
- 长时间高负载 SD 读写 + CC1101 并发 soak 未做;热插拔、USB MSC 仍未验。
- 日志里 `FuriHalSd: slow read ... took ld ms` 是既有 `%lld` 在 nano printf 下打印
  `ld` 的格式问题(与本次频率改动无关;1 MHz 时也出现)。
