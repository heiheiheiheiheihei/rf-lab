# DIV BLE-only 迁移(0.8.0-div.14,2026-12-12)

## Build

```bash
~/.platformio/penv/bin/pio run -d firmware-div -e div
python3 firmware-div/scripts/check_size.py
```

- app 1,892,336 B / 3,342,336 B = **56.6%**(div.13 为 58.9%)
- RAM **172,816 / 327,680 = 52.7%**(div.13 为 60.9%)
- ELF 中已无 `divhttp`/`DivHttp` 符号;`strings` 无 `DIV-R1`、无 `/api/hello|state|tools` 页面路径
  (WiFiServer 符号仍来自上游 legacy WiFi 攻击/扫描代码,不是 DIV 控制台)
- 固件 sha256 `214bcf3926e904edcb0055325fbbccc2f53876686e64edbdee714237b90cc9e1`
  (app 1,892,416 B;含 `BLE INFO` 的 `adv` 字段)

## Host

```bash
./firmware-div/tools/div_host_test.sh
```

- 49 工具/分类/danger/legacy 计数通过;`div_tools.h`、`ui_tokens.h` 一致
- ASan/UBSan `div_core_test`:0 failure
- 信封 JSON:`state.net.mode=off`、`caps.transport` 只有 `ble`(无 http/sse)、`ble.name=RF-Lab-DIV`

## Device

- 端口:/dev/ttyUSB0(CP2102,ESP32-S3 MAC 80:45:6b:43:c1:e4,16 MB)
- 烧录:`div_flash.py flash-app --backup div-v2-pre-mvp1-2026-12-05.bin`
  - 备份 sha256 `162fe889…b4c5` 校验通过
  - write/erase otadata/verify **OK**
- 串口 115200 启动:

```text
[ble] init begin, free heap=184396
[ble] init done, free heap=135752
[boot] BLE up (BLE-only console), background scanners deferred
[ble] console service up, name=RF-Lab-DIV heap=129752
[div] BLE-only console name=RF-Lab-DIV caps=0x27ff
[boot] ready
```

- `UI INFO` / `BLE INFO`(两次):

```text
UI active=1 screen=home focus=0 cat=0 page=0 tool= heap=129752
BLE conn=0 mtu=23 heap=129752
```

- 与 div.13 对比:BLE 初始化后 heap 从 ~30–66 KB 提升到 **~130 KB**;不再初始化 AP/STA,
  不再有 `[net] STA mode: BLE console disabled` 分支。
- **SD 仍失败**:启动期间持续 `Card Failed cmd 0x00/0x01`、`f_mount failed (3)`;
  与本次改动无关,div.13 同样存在。

## Clients(B3/B4 代码完成,未上机)

### Android

- 新增 `android/app/src/main/assets/div-console.html`:DIV BLE 控制台(扫描/连接/PIN/
  tools 分页/参数表单/ARM+confirm/state/event/ack)。
- `MainActivity` 启动时选择 **C3 实验台** 或 **DIV 掌机**;两者共用现有 BLE 桥。
- `./gradlew assembleDebug` 通过;APK 含 `assets/div-console.html`,大小 1,431,931 B。

### Watch

- 新增 `DivWatchActivity`(独立入口 "DIV BLE"):扫描/连接/PIN/状态/Sub-GHz
  CAPTURE/REPLAY/STOP/BAND 切换。
- `watch` debug APK 构建通过(140,650 B,sha256 `ac6c1cee…44661f0`);`watch/check.sh`
通过(protocol tests + lint + manifest),manifest 有两个 launchable activity,
第二个为 `DIV BLE`。
- 手表模拟器(API 27,402×476,`rflab-watch`)安装并启动 UI;截图
  `docs/evidence/2026-12-12-div-ble-watch.png`。
  **模拟器无 BLE 硬件**,界面显示 `NO BLE HARDWARE`,只验证布局与入口。

### 本地 UI 冒烟(无手机)

用 headless Chromium 注入 mock `RFBridge` 模拟 scan/connect/hello/auth/tools:

- 工具列表渲染出 `subghz.replay`、`wifi.scan`,状态 `ONLINE`、fw `0.8.0-div.14`;
- 截图:`docs/evidence/2026-12-12-div-ble-console.png`。

### 真机缺口

- CI:DIV build `48979840243`(head `65aa67f`)与 `48981003551`(head `015cf8c`)成功。
- 手机/手表都没有在线设备;B1 的 BLE 初始化只到 `[ble] console service up`(串口),
  没有 central 完成 GATT 连接、鉴权、tools 分页和命令回环。
- 因此 `hello/state/tools/cmd/event` 的 BLE 端到端仍是 **U**;不能把本次构建写成
  “BLE 已工作”。

## Unverified

- **BLE 未做端到端**:本机无蓝牙适配器(`lsusb` 无 BT,`bluetoothctl list` 空),也无手机/ADB,
  无法连接 `RF-Lab-DIV` 验证 hello/state/tools/cmd/event。`BLE INFO` 只能证明协议栈启动、
  未连接状态和 heap。
- Android/Watch 只做了构建与本地 UI 冒烟,**未在真机 BLE 上验证**;手机/手表均不在线。
- TFT 面板、Sub-GHz/IR/NRF 服务未在 div.14 上回归;本次只验证启动与 BLE 栈。
- `wifi.scan` 的 STA 临时扫描与 BLE 连接共存未测。
- 无 BLE OTA;USB 烧录是唯一更新路径。

## 结论

固件侧 **B1/B2 完成**:控制通道已收敛为 BLE-only,构建/主机测试通过,设备启动、BLE 栈初始化与广播(adv=1)已验证;端到端 BLE 与客户端迁移未完成。div.14 暂不打 tag,等 Android/Watch 真机验证。
