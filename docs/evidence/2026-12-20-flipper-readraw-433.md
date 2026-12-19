# 2026-12-20 · Flipper 移植:Read RAW 433.92 MHz 捕获 / 保存 / 回放(对端 C3)

关联:[`../09-ref-flipper-port.md`](../09-ref-flipper-port.md) ·
[`2026-12-20-flipper-p0-soak30.md`](2026-12-20-flipper-p0-soak30.md) ·
[`2026-12-19-flipper-rf-c3-followup.md`](2026-12-19-flipper-rf-c3-followup.md) ·
[`../02-plan.md`](../02-plan.md) §5.10

状态:**Device PASS(终版固件 `4fb52f2c…f458`)**。补齐 P1 中“Read RAW 433.92”未验项:
Sub-GHz → Read RAW 在 433.92 AM650 录制对端 C3 `SEND 1`(Princeton `0x555503`,433M),
保存为 `RAW_oh_no_habar.sub` 并经 Saved 载入回放,C3 解出 `RX id=1 band=433M code=5555034B`。
完成对端闭环,无 panic/OOM。

## 步骤与原始结果

自动流程日志:[`2026-12-20-flipper-readraw-433.txt`](2026-12-20-flipper-readraw-433.txt);
保存的 RAW 文件副本:[`2026-12-20-flipper-readraw-433.sub`](2026-12-20-flipper-readraw-433.sub)。

1. **频点设置**:`last_subghz.settings` 原为 315,000,000;Sub-GHz → Read → Config →
   Frequency 切到 **433.92 MHz**(界面 `433.92 AM650`)后退出;RPC 复读文件
   `Frequency: 433920000`。
2. **清旧 RAW**:删除旧 `/ext/subghz/RAW_oh_no_habar.sub`(315 捕获),避免 Name signal 撞名。
3. **捕获**:Sub-GHz → Read RAW(界面 `433.92 AM650`, [`start`](2026-12-20-flipper-readraw-433-start.png))
   → OK 开始 REC → C3 `SEND 1` 返回
   `ACK 0xF0 TX_OK` / `OK send id=1 band=433M code=5555034B (0xF0, 811ms)` →
   DIV 屏幕显示采样与波形([`rec`](2026-12-20-flipper-readraw-433-rec1.png))→ OK 停止。
4. **保存**:RIGHT → Name signal(默认 `RAW_oh_no_habar`,[`name`](2026-12-20-flipper-readraw-433-saved.png))
   → OK 保存成功并回到 RAW 载入态([`saved`](2026-12-20-flipper-readraw-433-saved.png))。
   RPC 读取 `/ext/subghz/RAW_oh_no_habar.sub`:
   - **24,611 B**,15 行;`Frequency: 433920000`,
     `Preset: FuriHalSubGhzPresetOok650Async`,`Protocol: RAW`;
   - **5,052 samples / 7,968.5 ms**;有效正脉宽 54–2,643 µs,含多帧
     (长帧间隔 `<-10 ms` 85 处;录制窗口跨多次 `SEND 1` 重发)。
5. **回放**:回桌面后重进 Sub-GHz → Saved → 选择 `RAW_oh_no_habar.sub` → 载入态
   (`433.92 AM650 RAW`, [`loaded`](2026-12-20-flipper-readraw-433-loaded.png))→
   按住 OK 6.0 s;对端 C3 串口收到:
   `RX id=1 band=433M code=5555034B`。
6. **退出健康**:`final locked False`、`final ping b'ping'`,无错误。

## 与 315 测试对照

| 频段 | C3 激励 | DIV 保存文件 | 回放 → C3 |
|---|---|---|---|
| 315.00 MHz(2026-12-19) | `SEND 21` → `5555034B` | `Frequency: 315000000`, 2,661 samples / 2,717 ms | `RX id=21 band=315M code=5555034B` |
| 433.92 MHz(本次) | `SEND 1` → `5555034B` | `Frequency: 433920000`, 5,052 samples / 7,968.5 ms | `RX id=1 band=433M code=5555034B` |

说明:本次录制窗口更长(多帧)因 RPC 截屏 + 流程等待,样本数不同不影响 RAW 格式与
回放闭环;原始脉冲序列见 `.sub` 副本。

## 边界

- 其它 Sub-GHz 协议族、TPMS、多键遥控、Jammer 实效、Bruteforce 实际发射仍未验;
  本测试只补齐 Read RAW 433.92 捕获/保存/回放。
- SD 侧 `last_subghz.settings` 现停留在 433.92 MHz(原 315),旧 `RAW_oh_no_habar.sub`
  已替换为本次 433.92 文件;旧 315 验证结果仍保留在
  [`2026-12-19-flipper-rf-c3-followup.md`](2026-12-19-flipper-rf-c3-followup.md)。
