# 2026-12-20 · Flipper 移植 P0:30 分钟 soak、JS Runner 退出竞态修复与终版回归

关联:[`../09-ref-flipper-port.md`](../09-ref-flipper-port.md) ·
[`2026-12-20-flipper-p0-scope-memory.md`](2026-12-20-flipper-p0-scope-memory.md) ·
[`2026-12-20-flipper-capability-matrix.md`](2026-12-20-flipper-capability-matrix.md) ·
[`../02-plan.md`](../02-plan.md) §5.10

状态:**Device PASS(终版固件 `4fb52f2c…f458`)**。首轮 30 min soak 在第 1298 s 暴露
一个 JS Runner 退出竞态并触发 CacheError 重启;修复 `js_app_free()` 视图释放顺序后,
80 轮 JS Runner 专项压力 + 完整 30 min soak 通过,无 panic/OOM/ViewPort lockup。

最终固件:`furi_esp32.bin` **2,610,944 B / `0x27D700`**(41.94% of `0x5F0000` 槽),
sha256 `4fb52f2ce6ef401a1ffe4b0fd8219b3e07afe73a0bcbdfadeec121f64fd2f458`
(ESP-IDF v5.4.1,`FLIPPER_BOARD=esp32div`)。修前首轮 soak 固件为
`1d03b912e97b7805a10bb43c783c7ccb221609e3db25601f0a04db321e8bf510`(仅差 `js_app.c`
的 4 行顺序修正)。产物副本与 `SHA256SUMS` 已在
`~/DSH/Dev/rf-lab/div-flipper-artifacts/` 更新;overlay/patch 用 clean clone +
`apply.sh` 复验通过。

## 1. 首轮 30 min soak:1298 s 处发现 JS Runner 退出竞态

脚本:`python3 firmware-flipper/device_soak.py --duration 1800 --serial 80:45:6B:43:C1:E4`
(UART0 日志 + RPC 每轮启动/退出 2 个应用、每 4 轮主菜单/锁屏菜单 + 截屏、每 10 轮
记录水位;应用列表见脚本 `APPS`,18 个内置应用轮转)。

首轮结果(`/tmp/soak30.json`,原始日志已保存为
[`2026-12-20-flipper-p0-soak30-crash.log`](2026-12-20-flipper-p0-soak30-crash.log)):

| 项 | 值 |
|---|---|
| 开始 / 崩溃时间 | `2026-12-20 01:05:14` → `01:26:52` |
| 持续 | **1298.1 s**(未满 1800 s) |
| 完成轮次 / 应用启动 | 144 轮 / 286 次(18 应用各 15–16 次) |
| 菜单检查 / 短截屏 / RPC 失败 | 35 / 0 / 0(崩溃前) |
| heap 启动最低 / 停止最低 | 95,544 / 90,604 B |
| 崩溃前最后日志 | `[DFB] end free=2572`(JS Runner 文件浏览器退出末尾) |

崩溃现象:

```text
Guru Meditation Error: Core  / panic'ed (Cache disabled but cached memory region accessed).
MMU entry fault error occurred while accessing the address 0x43cb3074 (invalid mmu entry)
Backtrace: 0x4038bc52:0x3fcc50e0 0x0004001d:0x3fcc51c0 |<-CORRUPTED
I (...) esp_core_dump_flash: Core dump has been saved to flash.
```

从 flash `0xbf2000` 读回 coredump(132 KiB)并用 `espcoredump.py info_corefile` + ROM ELF
解码(完整输出 [`2026-12-20-flipper-p0-soak30-coredump.txt`](2026-12-20-flipper-p0-soak30-coredump.txt)):

- `exccause = 0x47 (CacheError)`,`excvaddr = 0x3fcb306c`,
  MMU fault vaddr `0x43cb3074 (invalid mmu entry)`;
  `epc1 = 0x4200f178`(esp_core_dump), `epc2 = 0x4205229b`(usb cdc acquire),
  `epc4 = 0x4038bc55`(`_xt_context_save+97`);
- 崩溃任务栈回溯:
  `view_port_draw (view_port=0x3fce2268, canvas=0x3fcc54b4) @ view_port.c:244`
  ← `gui_redraw_fs @ gui.c:67` ← `gui_redraw @ gui.c:270` ← `gui_srv @ gui.c:626`;
  寄存器 `a8=0x8205ca55` 对应 `view_draw @ view.c:155`(由 view 的 draw callback 调用),
  即 GUI 线程正在绘制一个 `ViewPort` 的 view 时,调用了已损坏/失效的 view 回调地址。

### 1.1 根因:`js_app_free()` 先释放 view 再摘除 dispatcher

`applications/system/js_app/js_app.c` 原实现:

```c
static void js_app_free(JsApp* app) {
    console_view_free(app->console_view);                              // view_free(view)
    view_dispatcher_remove_view(app->view_dispatcher, JsAppViewConsole);
    loading_free(app->loading);
    view_dispatcher_remove_view(app->view_dispatcher, JsAppViewLoading);
    ...
}
```

JS Runner 启动时把 `ViewDispatcher` 以 Fullscreen 挂到 GUI 并切到 `JsAppViewConsole`。
文件浏览器关闭后 `dialog_file_browser_show()` 返回 false,`js_app_free()` 立刻执行;
此时 `view_port` 仍在 GUI Fullscreen 层、`current_view` 仍指向 console view。先
`console_view_free()` 会把 view 释放,而关闭文件浏览器的 viewport 已触发 GUI
重绘(`gui_update`)。GUI 线程在 `view_dispatcher_remove_view()` 取得 `gui_lock`
之前开始 `view_port_draw → view_dispatcher_draw_callback → view_draw()`,读到已释放
view 的 `draw_callback`(损坏为非法 MMU 地址)触发 CacheError。`loading_free()` 同样
在 `remove_view` 之前释放了 loading view(释放后 `remove_view` 还会对已释放 view 写
update_callback,属同一类 UAF)。

### 1.2 修复

`applications/system/js_app/js_app.c` 只调整为“先摘除再释放”,与其它应用
(Infrared/Sub-GHz 等)一致:

```c
static void js_app_free(JsApp* app) {
    // Unregister views before freeing them: the GUI thread may still be
    // redrawing this dispatcher's view port concurrently with app shutdown.
    view_dispatcher_remove_view(app->view_dispatcher, JsAppViewConsole);
    console_view_free(app->console_view);
    view_dispatcher_remove_view(app->view_dispatcher, JsAppViewLoading);
    loading_free(app->loading);

    view_dispatcher_free(app->view_dispatcher);
    furi_record_close("gui");
    free(app);
}
```

`view_dispatcher_remove_view()` 在 `gui_lock` 下把 `current_view` 置空并从字典摘除,
`gui_lock` 同时与 GUI 重绘线程互斥;之后才可安全 `view_free`。修复已进入
`patches/0001-esp32div-board.patch` 与最终固件 `4fb52f2c…f458`。

### 1.3 专项回归(80 轮 JS Runner 打开/关闭)

新增 `firmware-flipper/device_js_stress.py`(本次先用同逻辑脚本执行 80 轮):每轮
`app_start("js_app")` → 进入文件浏览器(每 3 轮插入一次 RPC 截屏流)→ DOWN/UP → BACK
关闭对话框 → 校验回桌面;同时采集 UART0 并检查 panic / `ViewPort lockup`。

结果(日志 [`2026-12-20-flipper-p0-js-stress.log`](2026-12-20-flipper-p0-js-stress.log)):

- `cycles=80`,`fails=0`,`elapsed=286.2 s`,末尾 `ping=b'ping'`;
- `Starting JS Runner` 80 次、`[DFB] end` 80 次,全部正常回到桌面;
- `Guru Meditation` / `Backtrace` / `panic` / `ViewPort lockup` 计数 **0**。

## 2. 终版 30 min soak(固件 `4fb52f2c…f458`)

命令与首轮相同(`--duration 1800 --serial 80:45:6B:43:C1:E4`),完整 UART0 日志与 JSON
汇总保存为 [`2026-12-20-flipper-p0-soak30.log`](2026-12-20-flipper-p0-soak30.log)、
[`2026-12-20-flipper-p0-soak30.json`](2026-12-20-flipper-p0-soak30.json)。

| 项 | 终版 soak 结果 |
|---|---|
| 开始 / 结束 | `2026-12-20 01:42:32` → `02:12:32` |
| 持续 | **1800.4 s**(完整 30 min) |
| 完成轮次 / 应用启动 | 201 轮 / **402 次**(18 个应用各 22–23 次,`js_app` 22 次) |
| 菜单检查 / 短截屏 / RPC 失败 | 50 / 0 / **0** |
| heap 启动最低 / 停止最低 | **95,652 / 90,688 B** |
| 首轮 / 末轮停止 free | 95,928 / 95,864 B |
| 日志错误(panic/OOM/Backtrace/assert/Task watchdog) | **0** |
| 末尾健康检查 | `final_ping = "ping"`,桌面截图 [`soak30-end`](2026-12-20-flipper-p0-soak30-end.png) |

- 全程 `Guru Meditation` / `panic` / `Backtrace` / `Task watchdog` / `assert failed` /
  `Out of Memory` / `ViewPort lockup` 均未出现;RPC `ping`/`app_start`/截屏流 402 次
  启停无失败,所有应用退出后回到桌面。
- heap 走势平稳:启动前空闲从首轮 95,928 B 缓慢收敛到最低 95,652 B(28 B 级碎片波动),
  应用退出后最低 90,688 B(个别应用退出后略低,下一轮恢复),无单调泄漏迹象;
  `ota_updater`/`js_app` 各完成 22 次完整启停。
- 原始日志:[`2026-12-20-flipper-p0-soak30.log`](2026-12-20-flipper-p0-soak30.log)
  (1,180,130 B);JSON 汇总:[`2026-12-20-flipper-p0-soak30.json`](2026-12-20-flipper-p0-soak30.json)。

## 3. 终版固件 Sub-GHz 自动功能复测

在修复固件上重跑先前 Playlist / Jammer / Bruteforce 自动流程(日志
[`2026-12-20-flipper-p0-subghz-extra.log`](2026-12-20-flipper-p0-subghz-extra.log)):

- **Playlist**:`/ext/subplaylist/p0_playlist.txt`(433 + 315 两个 `.sub`)→ C3 串口
  收到 `RX id=1 band=433M code=5555034A` 与 `RX id=21 band=315M code=5555034A`;
  退出日志 `App returned: 0`、`Application stopped. Free heap: 91052, min=14916`;
  界面见 [`subghz-playlist`](2026-12-20-flipper-p0-subghz-playlist.png)。
- **Jammer**:`Starting Sub-GHz (stack=8192, free=90852, largest=32768)` →
  `SubGhzJammer: Jamming on 315000000 Hz` → 停止 `Jammer stopped`(界面
  [`subghz-jammer`](2026-12-20-flipper-p0-subghz-jammer.png));退出 `Free heap: 91040,
  min=14916`;实际压制效果仍未有对端接收机可观测,不写成 verified。
- **Bruteforce**:菜单显示 `Sub-GHz BruteForcer 4.0` 攻击列表(界面
  [`subghz-bruteforce`](2026-12-20-flipper-p0-subghz-bruteforce.png)),启动/退出 0;
  攻击发射未验。
- `final ping b'ping'`,`app_lock_status=false`(回桌面),RPC 无异常。

## 4. 构建 / 主机测试 / 可复现性

- Build:ESP-IDF v5.4.1,`FLIPPER_BOARD=esp32div`;`furi_esp32.bin` 2,610,944 B
  (`0x27D700`,41.94% of `0x5F0000`),sha256 `4fb52f2c…f458`(与修前 1d03b912… 同尺寸,
  仅代码内容变化)。
- 主机测试:`python3 -m unittest discover -s firmware-flipper/tests -v` **16 tests OK**
  (10 flash + 6 RPC);`device_soak.py` / `device_js_stress.py` / `div_rpc.py` `py_compile` OK;
  仓库 `./tools/host_test.sh` 全绿。
- `apply.sh` 复验:clean `/tmp/fz_verify` @ `e4203106…` apply overlay+patch 后与沙箱
  `diff -rq` 仅剩 `managed_components/__pycache__`;无源文件差异。

## 5. 边界与未验

- 本轮修复的是 JS Runner 退出时的 GUI viewport 生命周期竞态;JS `.js` 脚本执行、JS
  绑定仍属未验;其它应用/场景 30 min 循环内未再出现 panic/OOM/lockup。
- IR/NRF24 空口、BLE 主机配对、BadUSB/U2F/USB-Storage 主机侧、Sub-GHz 其它协议族/
  TPMS/多键/Jammer 实效/Bruteforce 发射、WiFi `wlan` 应用裁剪、触屏/
  长按 Back/蜂鸣器/WS2812/RF Spectrum 实物画面仍按 P0/P1 文档保留为未验/下一批;
  Read RAW 433.92 已在终版固件另行闭环(`2026-12-20-flipper-readraw-433.md`)。
- 旧 `docs/evidence/2026-12-19-*` 数值未改动。
