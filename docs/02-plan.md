# RF-Lab 测试债务与开发计划(2026-11-27)

状态:**现行计划** · 基线 `master c7ae2a3`(已推送)· 0.8.0 M1a 已提交 `f55126f` · 对外固件/APK `0.7.2` · 设备 `RF-Lab-1B59`
单一所有者:**未完成测试登记 + 版本计划**。验收口径仍由 [`00-mvp.md`](00-mvp.md) §7 与
[`01-ui.md`](01-ui.md) §8 定义;实测事实只写进 [`evidence/`](evidence/);本文件只回答
「还差什么、谁做、怎么算过、先做哪个」。

> **路线状态(2026-12-19 起)**:主路线 = **Flipper Zero 固件全量移植到 ESP32-DIV V2**
> (`hw/esp32div-flipper`,`docs/09-ref-flipper-port.md`,`firmware-flipper/`,计划见 §5.10)。
> **暂时归档**:C3 固定码主线(0.7.2→0.7.3/0.8.0/0.9.0/1.0,Web/Android/Watch/uConsole/官网,
> §0–§5.6)与 DIV Arduino/Web 分支(`hw/esp32div`/`firmware-div`,§5.7–§5.9)。
> 下文 §0–§5.9 的旧结论/队列/测试债务保留为归档路线的历史计划,不再推进;
> 归档说明见 [`archive/README.md`](archive/README.md)。**当前只维护/执行 §5.10。**

## 0. 结论(先看)

1. **现役链路的最大风险仍是「证据与当前设备状态脱节」。**
   2026-11-21 真机出现「ESP→模块命令方向 0 应答」;11-22 只读巡检 `MODE single` 已回
   `F2`、`acks` 0→1,但**没有发 `SEND`**,空口发射仍未复测。设备已 OTA 到
   `fw=0.7.2 build=e0f155a`,码库 21/64;详见
   [`evidence/2026-11-22-release-0.7.2.md`](evidence/2026-11-22-release-0.7.2.md)。

2. **自动化基线已绿,merge 已配 required checks。**
   主机 C 测试 **11,312**(含 `SAN=1`)+ TUI 12、APP 36 checks、固件构建、站点检查都有,`ci.yml` 在 `master` 绿;`master` 的 host/static/firmware 三项 required checks 已于 2026-11-27 配置并核验,
   PR 合并会被阻断;**直接 push 仍可绕过**(按约束 13 保留发版流程)。见
   [`evidence/2026-11-27-ci-required-checks.md`](evidence/2026-11-27-ci-required-checks.md)。

3. **上机缺口集中在 4 类:**
   ① 射频空口(`SEND/LONG/STOP`、距离、幻码);
   ② BLE/APP 端到端(`SEND`、错误 PIN、写入持久化、Android 15);
   ③ OTA 失败路径(崩溃回滚、浏览器上传、AP 路径、真断电);
   ④ uConsole 真机、AP 模式外部浏览器、STA 运行中掉线。

4. **计划顺序:0.7.2「验证闭合」→ 0.7.3「UI 一键固件更新」→ 0.8.0「模块抽象/背板」。**
   0.8.0 M1a(仅 HAL 重构,行为零变化)已在 11-24 先行落地,**不改变 gate**;
   0.7.2 的 P0 关闭前,不做 0.7.3/0.8.0 的新能力。

## 1. 口径

| 词 | 含义 |
|---|---|
| **Build** | 只证明能编译/打包,不证明硬件行为 |
| **Host** | 主机单测/静态检查,不碰射频、不碰真机 |
| **Device** | 真机串口/HTTP/BLE/浏览器实测,必须记录固件 `build=`/`ui=` |
| **Unverified** | 没有可复现证据;不得写成「通过」 |
| **P0** | 阻断「现役链路可用」这一对外结论 |
| **P1** | 阻断「0.7.2 可发布/可回归」或会造成假绿/假状态 |
| **P2** | 覆盖率/工程化/体验补强,不阻断发布 |

「完成」至少需要:命令 + 产物/输出 + 证据文件;**Build 绿不能替代 Device 绿**。
射频项必须带接收器或学习遥控器的观察;BLE 项必须写手机型号/Android 版本与 PIN 结果;
UI 项必须写视口、浏览器与 console 结果。

## 2. 当前基线(2026-11-24)

| 项 | 结果 | 证据 |
|---|---|---|
| Git | `master c7ae2a3`(已推送);0.8.0 M1a 提交 `f55126f` | `git status` / `git log` |
| 主机测试 | 协议 76 + 码库 368 + 事件环 9,427 + OTA 41 + radio 114 + OLED/UI 1,286 = **11,312**;另有 TUI 12、`device_selftest` 18;APP 自更新 36 | `./tools/host_test.sh` / `./tools/app_update_test.sh` |
| Sanitizer | `SAN=1 ./tools/host_test.sh` 全过(CI 每次跑) | 2026-11-27 CI run |
| 固件构建 | v0.7.2 tag:1,126,928 B / 2,031,616 B(55.5%),RAM 27.5%;master M1a 干净构建:1,128,400 B(55.5%),RAM 90,308 B(27.6%);本地旧 `sdkconfig` 会多 ~26 KB | `cd firmware && pio run -e esp32c3` / CI |
| 合并守门 | `master` required checks:host / static / firmware;`strict=true`、`enforce_admins=false`、未要求 PR | `gh api .../branches/master/protection` |
| 官网静态验收 | `SITE OK`;1 条 WARN:`terminal.html` **127,587 B** > 120,000 B 告警线 | `python3 tools/site_check.py` |
| 设备现状 | `/dev/ttyACM0`,**`fw=0.7.2 build=e0f155a`**,`ui=d0824ba5`,STA `192.168.5.125`;码库 **21/64** | [`2026-11-22-release-0.7.2.md`](evidence/2026-11-22-release-0.7.2.md) |
| 设备自检 | `device_selftest --json`:**26 pass / 0 fail / 1 skip**(skip = 未加 `--tx`,未发 RF) | 同上 |
| 设备 UART 命令方向 | `MODE single` → `ACK 0xF2`,`acks` 0→1 | 同上 |
| 未执行 | `SEND/LONG/STOP`、BLE `SEND`、OTA 浏览器/回滚、uConsole、AP 浏览器 | — |

> **不要把这张表当发布验收。** 它只说明「主机是绿的、设备是活的」;
> 空口、BLE、OTA、uConsole 都还没有本次证据。

## 3. 未完成测试登记

### 3.1 P0 — 先关闭,否则不开始新功能

| ID | 待验证 | 当前缺口 | 通过标准 | 执行 |
|---|---|---|---|---|
| **RF-01** | 空口发射恢复 | 11-21 命令方向 0 应答;11-22 `MODE` 已回 `F2`,但没发 `SEND` | 冷启动后 `SEND 1` ×10 ≥9 次回 `F0`(~850ms);学习遥控器能复解码;失败次数/起始时间记录 | **U** |
| **RF-02** | `LONG` 持续 / `STOP` 释放 | 只有 `0xFE/0xFF` 状态,没有接收器观察 | `LONG` 期间接收器持续动作;`STOP` 后停止;重复 3 次 | **U** |

> TST-01(自检版本无关)与 REL-01(tag 构建 + Release 固件资产)已于 2026-11-22 关闭,
> 证据见 [`2026-11-22-device-selftest.md`](evidence/2026-11-22-device-selftest.md) 与
> [`2026-11-22-release-0.7.2.md`](evidence/2026-11-22-release-0.7.2.md)。

### 3.2 P1 — 0.7.2 验证/回归必须覆盖

#### 射频与设备

| ID | 待验证 | 当前缺口 | 通过标准 | 执行 |
|---|---|---|---|---|
| RF-03 | 433M 幻码 / 自动学码误收 | 越界帧过滤已进 0.7.2,`DEDUP` 后 21/64;24h 静态复测未做 | 24h 静态不新增;按键只增真实码;若无法过滤,至少 UI/串口明确告警 | U+A |
| RF-04 | 距离 15–50m | 未测 | 室内 15–50m 可收发;记录墙体/天线/供电条件 | U |
| RF-05 | 真断电 NVS | 只验证过复位/重烧,没拔 USB | 拔电 10s 再上电,码库/Wi-Fi/BLE PIN 保留(条数以测试前 `LIST` 为准) | U |
| RF-06 | 无屏降级 | 屏焊死,未上机 | 0x3C 不应答时仍启动、串口/HTTP 可用;`DISP SHOW` 可脱屏复核 | U |
| RF-07 | 72 字节 stray | 2026-11-15 教学期间一次,未复现 | 复现则解释来源;不能解释就保留告警并记录条件 | U |

> **RF-03 现状**:4B payload = `地址2/地址1/按键/osc`,身份不含 osc;地址/按键为 0 的
> 越界帧不学习并计入 `bad`。设备执行 `DEDUP` 后 `removed=11 count=21`,`bad=0`(未接收);
> 24h 静态复测仍未做。

#### BLE / Android

| ID | 待验证 | 当前缺口 | 通过标准 | 执行 |
|---|---|---|---|---|
| BLE-01 | BLE `SEND` | 已验连接/AUTH/`DISP TEST`/码表,未验 ARM→SEND | 手机 BLE 发 `SEND 1`,回显 `OK ... (0xF0)`,UI `tx` 事件刷新 | U |
| BLE-02 | 错误 PIN / 断线重连 | 未验错误 PIN 5 次锁定与重连 | 连续 5 次错误断开;正确 PIN 可重连;暂停广播按 `01-ui.md` §4 现状记录(当前实现是断开后重新广播,10s 暂停窗口未单独做) | U |
| BLE-03 | BLE 写入重启持久化 | 11-22 只确认写入与 UI 同步 | `NAME/GROUP/SYM/EDIT` 后重启,`LIST`/`/api/codes` 仍保留 | U |
| BLE-04 | BLE codes 快照完整性 | 2026-11-22 APP 码库空白(信封漏 `}` 已修);64 条大快照未验 | 手机 BLE 收到完整 `{"t":"codes","items":[...]}`;21/64 条都能显示;重连后仍刷新 | U |
| APP-01 | Android 15 edge-to-edge | 需要真机 | 状态栏/导航栏不遮内容;三视口无横向溢出 | U |
| APP-02 | 旧固件 0.6.x + 新 APK | 代码路径有,未真机组合 | 编辑入口禁用并提示;`LIST/SEND` 仍可用 | U |
| APP-03 | 自更新失败路径 | 真机只验成功路径 | 坏 SHA-256 / 签名不符 / 未允许安装 / 取消,均失败关闭且不装 | U |
| APP-04 | 官网 APK 下载安装 | 只从 Release 装过,未点官网 `latest/download` | 手机浏览器点官网按钮能下载并安装同版本 | U |
| APP-05 | 固件/APK 0.7.2 整机组合 | 设备已是 tag 构建,但 0.7.2 APK 未装 | 发布固件 + 发布 APK 同机跑 BLE/码库/发射回归 | U |

#### OTA

| ID | 待验证 | 当前缺口 | 通过标准 | 执行 |
|---|---|---|---|---|
| OTA-01 | 崩溃回滚 | 只有代码/编译,未构造崩溃镜像 | 新镜像启动即崩溃 → bootloader 回旧槽;串口/页面可见旧 `ui=` | A+U |
| OTA-02 | 浏览器上传 | `U` 面板已构建,只用 `ota.py`/curl 验过 | 真实浏览器选 `.bin` + token 上传,进度到 100%,重启后 `ui=` 正确 | U |
| OTA-03 | AP 模式 OTA | 只在 STA `192.168.5.125` 验过 | `192.168.4.1` AP 下同样 200/重启/保留 NVS | U |
| OTA-04 | 写 flash 时真断电 | 只测过 TCP 断流 | 写入中拔电,重启仍运行旧槽,不砖 | U |

#### Web / 官网 / uConsole

| ID | 待验证 | 当前缺口 | 通过标准 | 执行 |
|---|---|---|---|---|
| WEB-01 | 新皮肤全量上机 | 11-21 只覆盖码库页;全量皮肤与 `HW` 模态未回归 | 设备 LAN 页面 1440/1280/390 无溢出/console error;`HW` 模态正常 | U |
| WEB-02 | AP 模式外部浏览器 | 本机无 Wi-Fi 客户端 | 手机连 `RF-Lab-XXXX`,浏览器开 `192.168.4.1` 可操作 | U |
| WEB-03 | STA 运行中掉线回退 | 只有失败启动→AP 回退,没有运行中掉线 | 运行中关路由器/拔 AP,15s 内开 AP,页面可恢复 | U |
| WEB-04 | Pages 线上交互回归 | 部署后未在线点过 | 线上 ARM/SEND/LONG/STOP/模拟学习可用;零 `/api`、零外部请求 | U+A |
| WEB-05 | Safari / Firefox | 只在 Chromium 159 验过 | iframe + `postMessage` + SSE shim 在 Safari/Firefox 可用 | U |
| WEB-06 | 低端手机帧率 / 读屏 | 未测 | 低端机可操作;`aria-live`/tab 顺序可用 | U |
| UC-01 | uConsole 真机 | 只有主机 12 项 + PTY 布局 | 1280×720 字体/中文宽度可读;`Ctrl+Alt+R` 打开;HTTP 与串口模式都能操作 | U |

#### 工程化 / 发布

| ID | 待验证 | 当前缺口 | 通过标准 | 执行 |
|---|---|---|---|---|
| CI-03 | 文档一致性 | README/site/AGENTS 有旧版本号、旧测试计数 | 脚本校验版本/体积/条数/链接;过期值失败 | A |

> CI 已绿(host 含 `SAN=1`、static、`pio run -e esp32c3`);`master` required checks 已于 2026-11-27
> 配置并核验,**CI-05 关闭**。见 [`evidence/2026-11-27-ci-required-checks.md`](evidence/2026-11-27-ci-required-checks.md)。
> 剩余缺口是 CI-03:版本/体积/条数仍靠人看。

### 3.3 P2 — 覆盖率与硬化

| ID | 项 | 说明 | 执行 |
|---|---|---|---|
| CFG-01 | 本地 `sdkconfig` 漂移 | `sdkconfig.esp32c3` 是生成物;旧副本开 newlib + protocomm 安全层,构建比干净 CI 多 ~26 KB(1,154,240 vs 1,128,400) | 构建前删生成物;CI 记录尺寸;文档只用干净构建值 | A |
| COV-01 | BLE 分帧纯 C 单测 | 把按 `\n` 重组/分片逻辑从 NimBLE 回调里抽出,主机测 `MTU-3` 分片、半包、粘包 | A |
| COV-02 | `web_server` / `net` / OTA 流主机测试 | 目前只测 `rf34dl/codebook/link/ota_ticket/ui`;路由、状态机、上传流没有主机测试 | A |
| COV-03 | 64 条满库真机 | 主机覆盖 64 条最大载荷;真机 JSON/BLE 快照未压满 | U |
| COV-04 | 模块 VCC–GND / 冷启动失效曲线 | 11-21 只做到「重焊后短暂恢复」;没量电压、没做失效曲线、没换模块对照 | U |
| DOC-01 | `gen_wiring.py` 版本字面量 | SVG 里仍写 `● LIVE // 0.6.0`;应改为读固件版本或去掉版本号 | A |
| DOC-02 | 官网 demo 体积 | `terminal.html` 127,587 B 触发 120KB WARN;要么提高阈值并说明,要么压页面 | A |
| SEC-01 | BLE PIN 轮换 | 固件只生成/打印 PIN,无重置入口;证据日志曾含一次 PIN(已脱敏,历史提交仍可能保留) | 串口 `PIN RESET` 重新生成并持久化;文档说明 PIN 是应用层门 | A |
| WATCH-05 | 手表 APP 自更新 | 真机点 UPDATE:发现新版→下载→SHA-256/包名/版本/签名校验→系统确认安装;断网/取消失败关闭 | U |

> 手表 WATCH-01/03/04 的 46mm 部分已在 2026-11-22 关闭(OW20W1 / API 27);
> 剩余 WATCH-05。0.1.4 为 pre-release;`PackageInstaller` 失败后改走 `ACTION_VIEW`,
> 系统安装界面未验。见 [`evidence/2026-11-22-watch-update.md`](evidence/2026-11-22-watch-update.md)。

### 3.4 明确不做(不是测试债务)

滚动码克隆/重放、0.7.x 的原始 OOK 波形记录(0.8.0 CC1101 只做原始 RX/TX,见 ADR-001)、
扫频/RSSI/频谱、BLE 链路加密、secure boot/固件签名、云账户/公网访问、静默安装、应用商店分发。
这些是范围边界,不要用「未验证」包装成待办。

## 4. 关键风险与判断

1. **P0:把 11-15 的发射证据当成当前状态。**
   11-15 的 `F0` 是真的,但 11-21 模块命令方向失效也是真的;11-22 只证明 UART 恢复。
   **在 `SEND` 复测前,对外只能说「历史证据存在,当前待复测」。**

2. **P2:required checks 只守 PR,不守直接 push。**
   `master` 已配 host/static/firmware 三项 required checks(2026-11-27),PR 合并会被阻断;
   但按约束 13 仍允许直接 push 发版,所以 direct push 不走 gate。要更强的门就开
   「Require a pull request」——那会改发版流程,单独拍板。

3. **P1:模块故障可能是硬件/供电,不要用软件重试掩盖。**
   11-21 的现象是「整段 0 字节」,不是「迟到」;`ACK_WAIT_MS` 加大没有用。
   先量 VCC–GND、RXD 电平、焊点,再做冷启动失效曲线和换模块对照。

4. **P2:0.8.0 的四个模块不是同一类能力。**
   YS-RF34DL 是固定码编解码模块;CC1101 是原始收发器;NRF24L01 是 2.4G 包链路;
   SI4463/LR1121 是另一类。**不能把它们都写成「支持 315/433 固定码」**。
   0.8.0 必须先有「能力矩阵」,UI 按能力启用/禁用。

## 5. 开发计划

> 以下为规划假设:时间不含器件到货、打样、返修等待;**以 gate 为准,不以日历为准。**

### 5.1 0.7.2 — 验证闭合(收尾)

**状态**:0.7.2 已作为代码/兼容版本发布(tag `v0.7.2`,APK + `firmware.bin` + `SHA256SUMS`);
测试工具、CI、发布工程已落地。**只剩射频空口与端到端两类上机项**。

| 剩余 | 内容 | 执行 | 产出 |
|---|---|---|---|
| 射频 | 冷启动;焊点/电压;`SEND/LONG/STOP` ×10;接收器观察;距离 | U | 新 evidence + 失败次数表 |
| 端到端 | BLE `SEND`/错误 PIN/持久化;OTA 浏览器/回滚/AP;uConsole;AP 浏览器 | U | 每项一条 evidence |
| 文档/仓库 | README/site/AGENTS 版本一致;CI-03 脚本 | A | CI/文档更新 |

**0.7.2 退出条件(gate):**

- RF-01/RF-02 关闭,或有用户签字的「明确不做」理由;
- P1 中 BLE/OTA/WEB/UC 的阻塞项关闭;其余列为已知限制;
- 设备运行 `build=` 不含 `dirty` 的 tag 构建(已满足);
- CI 在 master 上绿(已满足);required checks 已配置并核验(2026-11-27);
- README/site/AGENTS 的版本、条数、体积与证据一致;
- 24h 静态无新增 433M 幻码(或已有明确告警/过滤)。

### 5.2 0.7.3 — UI 一键固件更新(建议 2–3 周)

**目标**:设备页里完成「检查最新版 → BOOT 物理确认 → 浏览器下载 → 设备校验 SHA-256 →
写入非运行槽 → 重启 → 显示新 build」,不再手工找 `.bin`/抄 token。完整行为契约见
[`01-ui.md`](01-ui.md) §3.4.1;手动「镜像 + token」上传保留。

**依赖**:0.7.2 gate 通过;双槽 OTA 的浏览器上传/回滚用例先有结果;Pages CORS 已核
([`evidence/2026-11-22-pages-cors.log`](evidence/2026-11-22-pages-cors.log))。

**不在范围**:Android APP 的 BLE OTA、设备自己拉 GitHub、固件签名/secure boot、APK 更新。

**已拍板(2026-11-22)**:物理确认 = **BOOT**;固件源 = **GitHub Pages**;0.7.3 **独立发版**。

#### 5.2.1 架构决策

| 决策 | 结论 | 理由 |
|---|---|---|
| 谁下载固件 | **浏览器**从 GitHub Pages 拉 | Pages `ACAO: *`;设备不需要 TLS/SNTP/CA bundle |
| 谁校验 | **设备**边写边算 SHA-256 | 设备页是 HTTP,不是 secure context,`crypto.subtle` 不可用;设备才是写入方 |
| 谁授权 | **BOOT(GPIO9)按住 2s** | 保留「远程不能单独 arm」;HTTP/BLE 不直接给 token |
| 固件放哪 | Pages `/firmware/manifest.json` + `/firmware/rf-lab-firmware.bin` | 稳定 URL、CORS 可用;Release 资产仅作归档/手动下载 |
| Pages 怎么来的 | CI 从最新 Release 取固件,部署时注入 `site/firmware/` | 不把 1.1MB 二进制提交进 git;master 的 Pages 部署也不会把固件冲掉 |

#### 5.2.2 里程碑

| 里程碑 | 内容 | 退出条件 |
|---|---|---|
| M1 后端 | `POST /api/ota/arm`、`GET /api/ota/arm/status`、`/cancel`;BOOT 检测;token 绑 IPv4;OLED `OTA WAIT/ARMED`;`X-RFLAB-SHA256` | 主机单测 + 真机:不按 BOOT 无 token;按住 2s 有 token;错 IP 401 |
| M2 UI | `CHECK LATEST` / `UPDATE`、manifest 校验、下载/上传进度、失败文案、手动 fallback、APP/BLE 禁用 | 本地 Chromium + 真机 LAN 全流程;console 无错 |
| M3 发布 | 构建固件、生成 `firmware-manifest.json`、Release 资产、Pages 注入 | tag Release 有固件+manifest+SUMS;Pages `/firmware/*` 200 且 CORS `*` |
| M4 端到端 | 正常升级、坏 SHA、旧固件、AP/离线、中断、断电、回滚、NVS | UI-26/UI-27 全过,证据落 `docs/evidence/` |
| M5 文档 | README/site 状态板、`01-ui` 验收、发布说明 | 版本/体积/状态一致 |

> 接口、manifest 校验、arm 契约与测试项见 [`01-ui.md`](01-ui.md) §3.4.1;本文件只留里程碑、依赖与 gate。

#### 5.2.3 风险 / 开放决策

1. **BOOT 可达性**:当前裸板可用;1.0 外壳必须给 BOOT 留可达(开孔/硅胶键)。
   若 1.0 结构做不到,单独立项硬件方案。
2. **Pages 可达性**:GitHub Pages 在部分网络不可达;失败必须回退手动上传,不能假装成功。
3. **无签名(未决)**:SHA-256 只保证字节一致,不保证来源;Pages/仓库被篡改仍可能下发恶意固件。
   是否在 0.8.x/1.0 加 detached signature,单独 ADR。
4. **AP 模式无外网**:浏览器查不到 manifest;只能手动文件或先接 LAN。
5. **内存/超时**:1.1MB 下载 + 上传;低端手机与慢 Wi-Fi 要设 8s 检查/300s 上传超时并给出可重试文案。
6. **Pages 触发**:release 完成后用 `workflow_run` 重新部署;任何部署路径都必须先
   hydrate 最新 Release 的固件,不能让 master 部署把 `/firmware/` 冲掉。

**0.7.3 退出条件:** UI-26/UI-27 全过;真机完成 happy path + 坏 SHA + 中断 + 旧固件拒绝;
Pages `/firmware/manifest.json` 与 `.bin` 均 200 且 CORS `*`;设备运行 tag 构建;
`/api/state`/SSE/串口无 token;AP/离线时手动 fallback 可用。

### 5.3 0.8.0 — 模块抽象层 + SPI 背板(建议 4–6 周)

**先设计,后写驱动。** 0.8.0 的难点不是「多写四个驱动」,是能力模型和硬件边界。

#### 5.3.1 三份 ADR/规格

| 决策 | 要回答的问题 |
|---|---|
| ADR-001 射频抽象接口 | `probe/init/learn_poll/send/long/stop/capabilities` 的最小接口;错误如何上报;哪些能力是模块可选 |
| ADR-002 舱位/供电/引脚 | SPI 共享 + 每舱 CS;是否需要每舱电源开关;3.3V LDO/去耦;C3 GPIO 预算;天线隔离 |
| ADR-003 码库模型 | 继续用 `band` 还是升级为 `module/profile/params`;YS 固定码与 CC1101 原始码如何共存;迁移路径 |

**状态(2026-11-24)**:[ADR-001](adr/ADR-001-radio-hal.md)(射频 HAL/干净室)与
[ADR-003](adr/ADR-003-codebook-raw.md)(码库/RAW 存储)已写;ADR-002 依赖背板 rev A,由硬件线定稿后写。
**已锁**:0.8.0 码库与分区表零改动;CC1101 只做原始 RX/TX;raw 只存 RAM(4,096 段)+ 浏览器 `.sub`;
`.sub` 导入排在 0.8.x 且只读。台账与依据见 [`04-ref-mynova.md`](04-ref-mynova.md)。

#### 5.3.2 能力矩阵(先写死,避免官网越权)

| 模块 | 频段/形态 | 固定码学习 | 固定码发射 | 原始 RX/TX | `LONG/STOP` |
|---|---|---|---|---|---|
| YS-RF34DL | 315/433 | ✅ 现役 | ✅ 现役 | ❌ | ✅ |
| CC1101 | 300–928 MHz | 需软件解码,首版不承诺 | 需软件编码,首版不承诺 | ✅ 首版目标 | ❌ |
| NRF24L01+ | 2.4G 包链路 | ❌ | ❌ | 包收发 | ❌ |
| SI4463 | 119–1050 MHz | 另案 | 另案 | 另案 | ❌ |
| LR1121 | Sub-GHz + 2.4G | 另案 | 另案 | 另案 | ❌ |

> 「原始 RX/TX」不等于「能复制固定码」。EV1527/Princeton 的位解码是另一件事,
> 要不要做、做到什么程度,由 ADR-001/003 决定;不在 0.8.0 默认承诺里。

#### 5.3.3 里程碑

| 里程碑 | 内容 | 退出条件 |
|---|---|---|
| M1 | `radio` HAL + YS backend 重构(**M1a 发射 ✅ / M1b 接收**) | 0.7.2 的 host/device 回归全过,行为零变化(金样本) |
| M2 | 背板 rev A + 舱位探测 | `BAY`/`PROBE` 能识别空舱/YS/CC1101;供电/发热/引脚记录 |
| M3 | CC1101 backend(原始 RX/TX) | 主机 mock + 真机收发;与 Wi-Fi/BLE 共存;Flash/RAM 预算达标 |
| M4 | NRF24L01 backend(2.4G 包) | 点对点包收发;UI 只显示包能力,不冒充固定码 |
| M5 | SI4463/LR1121(0.8.x) | 每个模块单独验收,不打包宣称 |

**进展(2026-11-24)**

- **M1a 完成(仅主机/构建,提交 `f55126f`)**:新增 `radio.c`(能力位/状态/错误)+ `radio_ys.c`(组帧/F0/FE/FF),
  `SEND/LONG/STOP` 已改走 HAL;帧与旧 `rf34dl_build_tx` 逐字节一致(单测直接对比)。
  主机 **11,312 checks**(新增 radio 114);干净构建 **1,128,400 B / 2,031,616 B(55.5%)**、
  RAM **90,308 B(27.6%)**(2026-11-27 CI;11-24 本地 `1,154,240 B` 来自未清理的 `sdkconfig`,
  以干净构建为准)。证据:[`evidence/2026-11-24-m1a-radio-hal.md`](evidence/2026-11-24-m1a-radio-hal.md)。
  **真机未复测**——空口行为仍以本文件 §3.1 的 RF-01/RF-02 为准。
- **M1b 未做**:`rf34dl_parser_t` 仍在 `main.c`,YS 能力位暂只有 `FIXED_TX|LONG`;
  迁完才置 `FIXED_RX` 并启用 `learn_poll`。
- M2 依赖背板 rev A;M3 未开始。

#### 5.3.4 0.8.0 测试策略

- **Host**:每个驱动的寄存器序列/状态机用 mock HAL 单测;YS 金样本回归;错误路径(空舱、ID 读错、SPI 超时)。
- **Device**:`PROBE`/`BAY` 自检;传导/近场收发(衰减器 + 假负载);接收器/学习遥控器观察;距离。
- **共存**:Wi-Fi + BLE + 2.4G 模块同时开;记录丢包/重连/功耗。
- **资源**:每加一个驱动记录 Flash/RAM;保持 OTA 槽 <70%,不把 1.94MB 用满。
- **UI**:能力矩阵驱动按钮禁用;空舱/不支持模块有明确文案;官网仍标「路线图」直到 Device 证据。

#### 5.3.5 外部参考吸收(MYNOVA RFC V2)

M1a 已落地;M2/M3 的驱动代码等背板与 0.7.2 gate。外部参考只做**判断**,台账与证据见
[`04-ref-mynova.md`](04-ref-mynova.md):

- **可拿**:CC1101 异步收发/4 档预设/RMT 分段接收/3 档灵敏度/长间隔回放/.sub 语法/HA 发现机制/
  主机测试 seam/打包脚本;全部按 TI 数据手册与公开格式**重写**,不拷 GPL 代码。
- **不拿**:上游 54,762 行里的 UI/游戏/音频/对讲;无 SHA-256 的 OTA;200 个 HA 实体;
  含凭据的备份;零鉴权的固件上传。
- **存储**:0.8.0 的 RAW 先做「RAM 内录制 + 浏览器上传/下载」,不动分区表;
  持久化到数据分区是 0.9+/1.0 的决定,需要与背板 USB 重烧合并。
- **首版主机测试**(M3):预设寄存器逐项回读;RX 进入 0x0D / TX 进入 0x13;PATABLE 两字节与
  FREND0;长段拆分与奇数原子补位;双帧才确认;取消/超时能退出。`.sub` round-trip 与 HA 发现
  放在 0.8.x/0.9.0。

**0.8.0 退出条件:** 至少一个新增模块完成「Device 可用 + 可重复测试」;YS 零回归;
能力矩阵与 UI/官网一致;没有把「能探测到芯片」写成「能收发」。

### 5.4 0.9.0 — 本地 MQTT + Home Assistant Discovery(建议 2–3 周)

**目标:把已有的 HTTP/SSE + 命令行接进本地自动化,不复制射频逻辑。**

| 项 | 计划 |
|---|---|
| 传输 | `esp-mqtt` over Wi-Fi;只连用户自己的局域网 Broker;不做云 |
| 配置 | Web 设置页填 Broker URI/用户名/密码/base topic;存 NVS;`MQTT TEST` 串口命令 |
| Topic | `rflab/<node>/state`(retained JSON)、`/event`、`/cmd`(subscribe)、`/availability`(LWT) |
| 命令 | `/cmd` payload 仍是既有命令行(`SEND 1`),不新增第二套语义 |
| Discovery | 快捷位 + `send_last`/`stop` 按钮 + 码库数/RSSI/uptime/电池传感器;**全码库实体不做默认**(开关另行评估) |
| 失败 | Broker 断开不清空本地 UI,自动重连;离线不影响串口/BLE/HTTP |
| 安全 | Broker 只开局域网;ACL 按 topic 限权;文档写明「MQTT 不是鉴权替代品」 |
| 测试 | Mosquitto 本地集成;retained/LWT/QoS0-1;断线重连;HA 自动发现;命令回执 |

**退出条件:** 真实 LAN 上 HA 自动出现实体;MQTT `SEND` 能让接收器动作;Broker 关掉后
本地 Web/BLE/串口仍可用;没有公网/云依赖。

### 5.5 1.0 — 产品化(建议 6–8 周)

外壳/结构、BOM 与替代料、装配/测试夹具、RF/EMC 预扫、法规与标签、10 台试产、
72h 老化、跌落/热、说明书与支持矩阵。**1.0 的门槛是「可重复制造 + 可重复测试」,
不是再添一个模块。**

### 5.6 版本与发布规则

- 版本只在固件/APK 有改动时发;纯文档/工具/CI 不重复打 tag。已发布的 `0.7.2` 不重发。
- 0.7.3 起每个 Release 至少附:APK(如改动)、`firmware.bin`、`firmware-manifest.json`、
  `SHA256SUMS.txt`、`build=`/`ui=`、CI run。0.7.2 已附 APK + `firmware.bin` + `SHA256SUMS`(无 manifest)。
- 0.7.3 起 `versionName`、tag、APK、固件、manifest 五处必须一致;官网状态板在发版后同步。
- Pages 部署时从**最新 Release**注入 `site/firmware/`,不把二进制提交进 git;
  master 的 Pages 重新部署不得把固件目录冲掉。
- 证据只写新文件,不改旧值;失败也写,失败比「没跑」有价值。

### 5.7 硬件分支:ESP32-DIV V2.0(2026-12-05,v4,全量覆盖)

- **定位**:DIV 是 **RF-Lab 的 ESP32-DIV 硬件分支**(`hw/esp32div`),不是独立产品、不替换 C3 主线。
  **C3 主线(0.7.2/0.7.3/0.8.0/0.9.0/1.0)与 RF-Lab 原方案(Web/BLE/Android/Watch/TUI、码库、
  双槽 OTA、测试/CI)全部保留**;DIV 只增加一个硬件目标。
- **目标**:以 DIV V2.0 为硬件,**49 个工具全量**(含攻击类)进新 UI;**Web / Android / Watch
  三端同契约**。方案 A++ = **TFT 全量重皮 + 工具描述符/通用面板 + BLE 三端 + 高频专用面板**;
  **不做远程镜像**。完整事实、方案与边界见 [`05-ref-esp32div.md`](05-ref-esp32div.md)。
- **状态**:方案 v4 完成(硬件分支 + 全量 + 三端 + 取消远程镜像);分支名/版本已定。
  **R1 交互补测完成(2026-12-05 21:15)**:五键 **20/20**、触摸校准+角点/漂移、SD 14.8 GB
  (探针 1 MHz 挂载/写读/热插拔)、IR RX/TX、WS2812 均 PASS;**stock 4 MHz SD 初始化失败**
  (探针 1 MHz 成功);**R1 = GO(有条件,21:30)**:R1-9 改 **N/A**——**本机无电芯**(拔 USB 立即断电),
  3.00/4.20 V 是无电池 USB 读数;NRF 三路在位,#2 发射弱(4/100);SD 1 MHz 修复(补丁 0003)已上机。
  设备原固件实为 **v1.9.1 SilentFOX + 8 MB 表**(不是文档假设的 v1.7.2/4 MB 表);
  **R2 构建/备份/烧写闸已实测;首个 TFT shell preview `0.8.0-div.1` 已上机(1,809,792 B / 54.1%)**。
  **R3 可开工;桥接/TFT 外壳代码在 R3 规格评审通过前不写**,当前判定见
  `docs/evidence/2026-12-05-div-v2-bringup.md` §1.12–§1.14 与 §6。
  **R4/R5 MVP-1 已上机(2026-12-06,`0.8.0-div.3`,commit `e01755d`)**:共享 `web/` 内的
  DIV 控制台(49 工具/8 分类/6 个专用面板)、12 个服务工具(wifi/ble/nrf/subghz/ir/sys)、
  HTTP/SSE(chunked hello/tools)、TFT 通用面板 + ARM/confirm + STOP 幂等;**设备验收
  0 failures,13 张快照**,证据 [`evidence/2026-12-06-div-mvp1.md`](evidence/2026-12-06-div-mvp1.md)。
  **0.8.0-div.4(2026-12-06,commit `0a4b629`)**:真机浏览器验收(主机无 Wi-Fi 网卡,经
  `tools/div_serial_http_proxy.py` 串口隧道,页面用固件内嵌同一 gzip)证明桌面/移动布局、
  49 工具、wifi.scan 真数据(15 AP 表)与 ARM 状态;修复 **SSE done/err 事件因 16 KB 分配
  失败而丢失**(改 8 KB)、**Web 表格无数据源**(新增 `/api/rows`)、串口 hello 截断(流式探针)。
  证据 [`evidence/2026-12-06-div-browser.md`](evidence/2026-12-06-div-browser.md)、
  [`evidence/2026-12-06-div-mvp1-b.md`](evidence/2026-12-06-div-mvp1-b.md)。
  **0.8.0-div.5(2026-12-06,commit `5b83ec6`)**:R6 BLE 控制通道上机——同一
  hello/state/event/ack 信封走 GATT(div.13 时 `6e400001/2/3`;div.14 起 `5a3d0001/2/3`),PIN 鉴权 + 5 次错断开,`get tools`
  分页逐条描述符;C3 作 central 实测 MTU 247、hello、未鉴权 code=12、wifi.scan ack+done、
  1 Hz state、错 PIN 断开。顺带修 **BLE 广播拖慢 WiFi scan**(广播期间 7080 ms → 暂停后
  3382 ms)与 **/api/events 大块 malloc OOM**(改逐条流式)。证据
  [`evidence/2026-12-06-div-ble.md`](evidence/2026-12-06-div-ble.md)。
  **0.8.0-div.6(2026-12-06,commit `99b49c7`)**:Sub-GHz 捕获/回放加固——毛刺合并、
  静默即停、只留最长帧(无信号时 4096 边/27 假帧 → 信号时 51 边/1 帧);修 RAM replay
  永远 running(`s_stage` 0→10)与一帧跨 tick 拆散(400 ms 预算);新增 `SUBGHZ EDGES/TXTEST`
  诊断。**回放闭环仍未通过**:DIV `MARCSTATE=0x13`、波形逐边可核对,但 C3 不打印
  `RX/LEARN`,`MON ON` 无字节;证据 [`evidence/2026-12-06-div-replay.md`](evidence/2026-12-06-div-replay.md)。
  **0.8.0-div.7(2026-12-06,commit `589b819`)**:BLE 低 MTU 加固——MTU 23 下按连接间隔
  限速分片,修复描述符截断/拼接与 ack/event 丢失;C3 `c3ble23` 实测 2 条完整描述符、ack、
  `event done aps=17`,MTU 247 回归通过。证据
  [`evidence/2026-12-06-div-ble-mtu.md`](evidence/2026-12-06-div-ble-mtu.md)。
  **0.8.0-div.8(2026-12-06,commit `e3bf30b`)**:Sub-GHz 解码/回放闭环——捕获解出
  EV1527 24 bit 并在 sidecar 存码,回放按解码码再生波形;C3 `SEND 1`(5555034B)→ DIV
  解出 `555503` → C3 `RX id=1 code=5555034C`(第 4 字节为 C3 侧元数据)。C3 的 YS-RF34DL
  一次空口解码后失聪,需断电重上电。证据
  [`evidence/2026-12-06-div-decode-replay.md`](evidence/2026-12-06-div-decode-replay.md)。
  **0.8.0-div.9(2026-12-06,commit `351e802`)**:315 MHz 支持——`freq` 参数 315/433.92,
  捕获/事件/文件头/回放统一;实测 C3 `NEW 315 5555034B` → DIV `code=555503`@315.000 →
  回放 → C3 `RX id=21 band=315M code=5555034C`。证据
  [`evidence/2026-12-06-div-315mhz.md`](evidence/2026-12-06-div-315mhz.md)。
  **0.8.0-div.10(2026-12-06,commit `cfbbd55`)**:STA 上行——AP 常开 + 可选 STA(AP+STA),
  `POST /api/wifi` / `/api/wifi/clear`,凭证存 SD 并在重启后自动重连;实测 C3 AP 下
  DIV `192.168.9.2` 可被 `GET /api/state`(200)与 `POST /api/cmd`(202)控制。证据
  [`evidence/2026-12-06-div-sta.md`](evidence/2026-12-06-div-sta.md)。
  **0.8.0-div.11(2026-12-06,commit `d0a5492`)**:Web 页面流式发送——50 KB gzip 页面
  原来一次 50 ms 写入被截到 5578/50162 B(浏览器等/重试);改为每 tick 8 KB + 100 ms 预算,
  并加 `Cache-Control: max-age=300`,实测 50162 B / 622 ms。证据
  [`evidence/2026-12-06-div-page-load.md`](evidence/2026-12-06-div-page-load.md)。
  **0.8.0-div.12(2026-12-06,commit `7264356`)**:STA 链路稳定性/速度——`sockWrite` 改
  `WiFiClient::write`(修复 raw lwip 在 ~3.5 KB 后卡死 STA),tools 描述符批量写;Mark LAN +
  host 有线实测 state 0.02 s / hello 0.81 s / tools 0.27 s / page 0.63 s,命令与 SSE 正常。
  证据 [`evidence/2026-12-06-div-sta-mark.md`](evidence/2026-12-06-div-sta-mark.md)。
  **0.8.0-div.13(2026-12-06,commit `0980667`)**:STA 掉线根因——BLE 栈与 STA 共存,
  持续发送会拖死链路。STA 模式不初始化 BLE 栈并关 modem sleep;AP 模式保留 BLE。
  Mark LAN 连续 3 轮:ping 3–9 ms、hello 0.39 s、tools 0.09 s、page 0.42–0.51 s。
  代价:STA 模式无 BLE 控制通道。证据
  [`evidence/2026-12-06-div-sta-ble-coex.md`](evidence/2026-12-06-div-sta-ble-coex.md)。
  **未闭环**:手机在 DIV AP 下直连、IR 发射、`/api/profiles`;当时 37 个 LEGACY 工具的桥接缺口后续在 div.50/51 收口(当前剩 14 条范围外,见 §5.9.6);
  STA+BLE 真正共存未解决;SD 卡座偶发 `Card Failed`;Phase 1(HTTP 任务)搁置;公开 Release
  仍因许可冲突 NO-GO。未改任何 C3 gate。
- **顺序**:R1 体检 → R2 构建/分区对齐 → R3 设计系统/外壳/描述符 → R4 TFT 重皮 wave 1 →
  R5 通用面板 + 核心服务 → R6 BLE 控制通道 → R7 Android APP → R8 手表 APP →
  R9–R10 重皮/描述符 wave 2 → R11 发布。
- **分支规则**:`web/`、`android/`、`watch/`、`tools/`、`docs/` 以 `master` 为准;
  DIV 需要改 UI/契约时先合 `master`,再 merge 到分支,避免两份页面/两个客户端。
  `master` 的 required checks 不变;分支额外跑 `div-build`;DIV tag 用 `v<ver>-div.<n>`,
  C3 的 Release/tag 不受影响、不混发。
- **边界**:旧菜单保留为 LEGACY 兜底;手表只做简化遥控,不做全量 UI;官网是否展示攻击类
  是单独的文案决策。
- **开工前置**:V2.0 到机(✓)、原固件可回滚(✓ 16 MB 整片备份 + 恢复启动验证)、
  `flash_id`/PSRAM/PCF/I²C 实值写进 `docs/evidence/`(✓ R1 §3.1)、R1 交互项
  (按键/触摸/SD/IR/WS2812/BLE 连接)已补(✓ §1.10/§1.11)、R1-9 已记 **N/A**(无电芯,§1.14);
  **R1 gate 已 GO(有条件,21:30);R3 可开工,桥接/TFT 外壳代码待 R3 规格评审**。

## 6. 执行顺序(当前)

| 顺序 | 任务 | 执行 | 依赖 |
|---|---|---|---|
| 1 | 冷启动 + 焊点/电压 + `SEND/LONG/STOP` ×10 + 接收器观察 | U | 自有接收器/学习遥控器 |
| 2 | BLE `SEND`、错误 PIN、写入重启持久化 | U | 手机 + 设备 |
| 3 | OTA 浏览器上传/崩溃回滚/AP;uConsole;AP 浏览器;STA 掉线 | U | OTA 镜像/token、路由器 |
| 4 | CI-03 文档一致性脚本(required checks 已于 11-27 配置) | A | 无 |
| 5 | 关闭 0.7.2 gate 后,再开 0.7.3 M1 后端(arm/BOOT/SHA-256) | A+U | 1–4 |
| 6 | 0.8.0 M1b 接收解析迁入 backend;M2 背板 rev A | A+U | M1b 无;M2 需背板 rev A |

**并行原则:** 需要硬件的(U)和纯主机的(A)分开跑;A 不阻塞 U,A 也不替 U 下结论。
**停止线:** 第 1 项没有结果前,不接受「空口发射已恢复」;0.7.2 gate 关闭前,不开始 0.7.3/0.8.0 的新能力。

### 5.8 DIV 路线图(2026-12-11,基于 div.13 实测)

> **2026-12-12 修订**:产品决定取消 AP/STA/HTTP/内置 Web,控制通道改为
> **BLE-only + TFT**。本节 P2 的 LAN/Web 内容由 §5.9 取代,射频阶段 P3/P4 仍有效。
> 决策记录见 [`adr/ADR-004-div-ble-only.md`](adr/ADR-004-div-ble-only.md)。

**定位**:DIV 是 **RF-Lab 的可携带射频前端**,不是第二个 C3 产品。RF-Lab 的 Android/Watch/
uConsole/Web 是控制端,DIV 负责"到现场、开射频、抓/发/扫"。路线图只做这个定位内的事。

#### 5.8.1 当前基线(div.13,已上机)

- 固件 0.8.0-div.13:49 工具描述符、TFT 12 高频工具 + 通用面板、HTTP/SSE、6 类服务、
  Sub-GHz 315/433 EV1527 解码/回放闭环、页面流式加载、Mark LAN(STA 模式)。
- 实测:Mark LAN `state 12 ms / hello 0.48 s / tools 0.10 s / page 0.15 s`(Phase 1 v2,
  未合并);单 loop 交付版 page ~0.45 s;AP 设备检查 0 failures。
- 资源:RAM 60.9%(199,488/327,680)、无 PSRAM、BLE 关闭时 heap ~66 KB;Flash 58.9%。

#### 5.8.2 硬件限制 → 设计规则

| 限制 | 规则 |
|---|---|
| 无 PSRAM、heap 30–66 KB | 不做全频段 SDR/瀑布图;RSSI 扫描按频点增量做;响应缓冲用静态/小缓冲 |
| BLE 与 STA 共存会拖死链路 | **二选一**:AP+BLE 或 STA-only;STA 模式关闭 BLE(已实现),不做"同时" |
| NVS 写入丢失、SPIFFS 挂载失败、SD 卡座偶发 Card Failed | 先修存储;控制配置**不依赖 SD**;SD 只放采集/日志 |
| NRF#1 失效、IR 与 NRF#3 共用、无 GPS/RFID | 只做 #2/#3、IR、CC1101、WiFi/BLE 扫描;缺硬件的工具保持 `cap_missing` |
| 单 loop 已满足延迟 | 不追 RTOS 重写;Phase 1(HTTP 任务)只作为 STA 可选优化 |
| HTTP 无登录 | 明确"信任 LAN";可选加 PIN/token(应用层,不是加密) |
| USB/供电偶发掉线 | 现场用带供电 hub/短线和固定电源;验收先查枚举 |

#### 5.8.3 RF-Lab 优势怎么用

| RF-Lab 资产 | 用法 |
|---|---|
| Android APK + BLE 桥 + OTA/自更新 | 扩展成 **DIV 控制端**(先 HTTP/SSE,后 BLE),不另做 DIV APP |
| Watch/uConsole 客户端 | uConsole 直接用 Web 控制台;Watch 先做只读状态/告警 |
| 码库/EV1527 处理 | DIV 采集 → RF-Lab 码库导入/去重/命名;DIV 只存原始 + 解码码 |
| Web UI/设计 token | DIV 已复用;后续面板继续共用,不复制第二套视觉 |
| CI / 证据 / 发版流程 | DIV 沿用 tag/CI/evidence;新增 LAN 自动化验收 |
| C3 测试夹具 | C3 做 AP + HTTP 客户端探针,补上"主机无 WiFi 网卡"的自动化缺口 |

#### 5.8.4 阶段与验收

| 阶段 | 内容 | 工作量 | 验收 |
|---|---|---|---|
| **P0 基线恢复** | USB/供电修复;回刷 div.13;把 C3 AP 探针做成 `div_lan_check.py` 自动验收 | 1–2 天 | AP 设备检查 0 failures ×3;LAN 3 轮全绿 |
| **P1 存储与连接策略** | 定位 NVS/SPIFFS 异常;实现可靠配置存储(LittleFS/专用扇区);STA 凭证不依赖 SD;clear 真正生效;模式写进 state/契约 | 1–2 周 | join→reboot→clear 10 轮;无 SD 仍能保存;STA 失败 15 s 回 AP |
| **P2 客户端复用** | Android 加 DIV target(HTTP/SSE over LAN/AP、WebView 控制台、mDNS `div.local`);uConsole 直接用 Web;Watch 只读 | 2–3 周 | 手机在 Mark LAN 打开 DIV、发命令/STOP;无新协议 |
| **P3 射频纵深** | CC1101 FSK/GFSK 原始寄存器收发;RSSI 频点扫描;码库导入/导出;NRF24 被动嗅探增强 | 3–5 周 | OOK 315/433 回归;FSK 需第二接收端(受硬件限制,先做寄存器自检) |
| **P4 任务化/自动化** | "作业":采集→解码→存→回放,参数化、可排队、可审计;Android 侧作业 UI | 3–4 周 | 无人值守跑完,失败可见,日志可选 SD |
| **P5 硬件改版(可选)** | PSRAM、BLE+WiFi 共存、可靠 SD/供电、双射频 | 立项级 | 只有 P2–P4 被硬件卡住才启动 |

#### 5.8.5 优先级判断

1. **P1 存储** > P2 客户端 > P3 射频:配置存不住,客户端和功能都不可交付。
2. **不做**全频段 SDR、BLE+STA 同时、GPS/RFID、NRF#1、攻击类功能进新 UI。
3. Phase 1(HTTP 任务)只在 STA 模式启用;AP 模式保持单 loop,避免 BLE 共存问题。

#### 5.8.6 开放决策

- STA 模式关闭 BLE 是否可接受,还是做"BLE 仅未连接时广播"?
- 配置存储用 LittleFS、专用 flash 扇区,还是修好 NVS?
- Android 先 WebView 还是直接原生面板?
- FSK 验证需要第二台 CC1101 接收端(当前只有 C3 的 YS 模块,不支持 FSK)。

### 5.9 BLE-only 迁移(2026-12-12,取消 AP/STA/HTTP/Web)

**目标**:DIV 只保留 **TFT + BLE**;Android 与 Watch 是唯一外部控制端。设备不再提供
WiFi AP/STA、HTTP/SSE、内置 Web 控制台。决策与后果见
[`ADR-004`](adr/ADR-004-div-ble-only.md)。

#### 5.9.1 现状与差距

| 项 | div.13 | 目标 |
|---|---|---|
| 控制通道 | HTTP/SSE + BLE + TFT | **BLE + TFT** |
| WiFi | AP/STA、凭证、`/divnet.txt` | 删除 |
| Web | 设备 serve `web/` | 删除(页面可转 APK 资产) |
| BLE | NUS UUID、`DIV-R1`、JSON | RF-Lab UUID、`RF-Lab-DIV`、JSON |
| 客户端 | Android/Watch 只认 C3 契约 | 增加 DIV target/JSON presenter |
| 更新 | HTTP/OTA 规划 | **USB 烧录唯一路径** |

#### 5.9.2 实施顺序

| 阶段 | 工作 | 依赖 | 验收 | 状态 |
|---|---|---|---|---|
| **B0 契约冻结** | ADR-004;契约 v2 删除 HTTP/AP/STA;定义 BLE 分帧/MTU/PIN/错误码 | 无 | 文档 review;host test 计划 | **完成** |
| **B1 固件瘦身** | 删 `div_http/div_net/div_web_asset/embed_web`;BLE 改 UUID/名字;去掉 STA 判断;`wifi.scan` 只临时开 STA | B0 | 构建通过;无 HTTP/Web 符号;RAM/Flash 下降 | **完成**(RAM 52.7%,Flash 56.6%) |
| **B2 主机回归** | 删 HTTP/LAN 用例;`state.net.mode=off`、`transport=ble` 断言 | B1 | `div_host_test.sh` 全绿 + ASan | **完成** |
| **B3 Android DIV target** | 扫描/连接 `RF-Lab-DIV`;DIV 控制台(本版为独立 BLE 页面,后续可换同源页面 shim) | B1/B2 | 手机:连接→PIN→tools→cmd→state/event 30 min | **完成(2026-12-13,div.15)**:realme RMX3706/Android 16 实测 14/14 + 120 s 长连;工具 49 条 0.8 s、`wifi.scan` aps=16、STOP 幂等;修掉板端发送丢包/客户端丢队列/danger 门控三处缺陷。证据 [`evidence/2026-12-13-div-phone-ble.md`](evidence/2026-12-13-div-phone-ble.md) |
| **B4 Watch MVP** | 独立 `DivWatchActivity`:连接、状态、CAPTURE/REPLAY/STOP、BAND | B1 | OPPO Watch 2 真机 | **代码/构建完成,真机待验** |
| **B7 控制台诚实门控** | 按 `gate`/`legacy` 禁用并标注;分类 chip;STOP 恒可用 | B3 | 49 条可分筛、legacy/缺硬件不可误发 | **完成(2026-12-13,客户端)**:13/13 回归通过,证据 [`evidence/2026-12-13-div-console-ux.md`](evidence/2026-12-13-div-console-ux.md) |
| **B6 表格快照** | `get rows`(契约 §3.7.1):wifi/ble/nrf/sd 行快照,客户端渲染表格 | B3 | 手机端表格行数与 `aps` 一致、列序与 `stream.fields` 一致 | **完成(2026-12-13,div.16)**:`wifi.scan` 15 行/4 列上机通过;`ble.scan`/`nrf.scanner`/SD 两张表未逐个上机。证据 [`evidence/2026-12-13-div-rows-table.md`](evidence/2026-12-13-div-rows-table.md) |
| **B8 射频稳定性 + 控制台门控收尾** | CC1101 bring-up 重试、未鉴权不下发、danger 分级规则 | B3/B6 | 上机 capture/replay 闭环 + 16/16 验收 | **完成(2026-12-13,div.17)**:断电后 14 轮 capture/replay + 3 次 TXTEST 正常;`capture→stop pulses=34`、`replay pulses=34 freq=315.000 x3`;16 checks 0 failed;CC1101 偶发锁死只能整机断电清,已加 2 次重试兜底。证据 [`evidence/2026-12-13-div-console-ux.md`](evidence/2026-12-13-div-console-ux.md) |
| **B9 Flipper Sub-GHz 协议复用 + ir.saved 桥接** | 引入 Flipper 静态 OOK 协议(含 `.sub` Key/RAW、Flipper encoder 回放);`ir.saved` 接入服务并兼容上游 IRR1 格式 | B8 | host 回归 + 免射频串口上机 + 空口待测 | **完成(2026-12-19,div.50)**:代码/Host 回归 + 免射频串口上机通过;空口与 `ir.saved` 真发送未复测。证据 [`evidence/2026-12-19-div-flipper-subghz.md`](evidence/2026-12-19-div-flipper-subghz.md) |
| **B10 Sub-GHz jammer/brute + 36 静态协议** | 复用上游 SubBrute 的频点/LFSR(taps 抽到 `div_brute.h`),`subghz.jammer`/`subghz.brute` 接服务;补齐剩余 3 个静态 Flipper 协议 | B9 | host 回归 + 描述符门控;发射待操作者在场 | **代码/Host/门控 + 315 空口闭环 + jam_detect 载波验证完成(div.52 `48a00fb`)**;jammer/brute 频谱效果受单接收机限制未测。证据 [`evidence/2026-12-19-div52-full-verification.md`](evidence/2026-12-19-div52-full-verification.md) |
| **B11 BLE 工具桥(airtag/skimmer/spoofer/sour_apple/airtag_spoof)** | 被动检测复用上游 `parseAppleAdv`/skimmer 特征表;广播复用上游 `BleSpoofer`/`SourApple`/`AirTagSpoofer` payload;`divble` 增加广告 override/restore | B10 | host/构建;被动扫描与广播真机待验 | **代码/构建 + C3 对端全量验证完成(div.52 `48a00fb`)**:广播 payload/无控制名、skimmer 伪 HC-05、airtag_sniff FindMy、控制信道 MTU255/auth/tools/cmd。修复 `s_advStartMs` 与 scan-response 泄漏。证据同上 |
| **B12 NRF 工具桥(proto_kill/ble.jammer/esb_replay/mousejack_scan/inject)** | 复用上游信道表/`MouseJack::analyzeForService`/`MouseJackInject` HID 映射;RF24 常量载波/捕获回放/注入状态机 | B11 | host/构建;发射/接收真机待验 | **代码/构建 + 部分真机验证(div.52 `48a00fb`)**:BLE 扫描计数在 jammer/proto_kill 下下降;scanner/esb_sniff/capture/scan 状态通过;历史 `mousejack_scan` 发现 1 vuln、`esb_replay` capture=8;当前 #1 捕获窗口为 0。`mousejack_inject`/replay 对端未验。证据同上 |
| **B13 WiFi 工具桥(packet_monitor/beacon/deauth/probe/deauth_detect/portal/hidden/wps/arp/karma)** | 被动监听/主动 raw 802.11 状态机;beacon/probe/deauth/hidden 复用上游 bridge;WPS 用 `wifi_ap_record_t.wps`;ARP 用 lwIP `etharp_*`;portal/karma 为 AP+DNS+HTTP 简化实现 | B12 | host/构建;各模式真机待验 | **代码/构建 + C3 对端全量验证(div.52 `48a00fb`)**:portal/karma STA+HTTP+DNS+凭据、beacon/probe/deauth 帧、deauth_detect、ARP hosts=1、packet_monitor、WPS scan(0)、hidden deauth 帧。WPS 正向/隐藏 reveal 缺第三 STA,见 Unverified。证据同上 |
| **B14 全部验证 + 缺陷修复** | 以 C3 临时 BLE/WiFi 对端 + 原固件 Sub-GHz 对端验证全部主动/被动工具;修复 BLE 定时器/scan-response、WiFi deinit/AP/DHCP/内存、ARP 字节序、串口事件缓冲、WPS 静态 RAM | B10–B13 | 全部工具/对端测试 + Build/Host/CI | **完成(2026-12-19,div.52 `48a00fb`)**;未验项(空口频谱/无主 MouseJack/WPS 正向/hidden reveal)已在证据列明。证据 [`evidence/2026-12-19-div52-full-verification.md`](evidence/2026-12-19-div52-full-verification.md) |
| **B15 RAM 优化 A 组** | 串口 OTA 行缓冲改为仅 OTA 激活时 8 KB 按需分配；BLE `s_out` 4096→2048；超长非 OTA 行整行丢弃 | B14 | Build/Host/OTA/串口/BLE/portal 回归 | **完成(2026-12-19,div.53 `15ee6dc`)**:链接 RAM 52.7%→**49.8%**(-9,720 B);heap +9.7 KB;OTA 行缓冲 ABORT 后释放。证据 [`evidence/2026-12-19-div53-ram-optimization.md`](evidence/2026-12-19-div53-ram-optimization.md) |
| **B16 RAM 优化 B 组(LEGACY 大数组)** | PacketMonitor/Replay FFT、WPS/Hidden/ARP/Karma 状态数组、BleSniffer 单例改为按需 heap；退出释放 | B15 | Build/Host/服务回归;旧菜单部分回归 | **完成(2026-12-19,div.54 `6976a88`)**:链接 RAM 49.8%→**43.7%**(-19,848 B);boot heap 95.5→**115.4 KB**;portal heap 39.1→**59.0 KB**。WPS/Hidden/ARP/Karma/Replay 旧画面逐个回归未完成。证据 [`evidence/2026-12-19-div54-legacy-heap.md`](evidence/2026-12-19-div54-legacy-heap.md) |
| **B17 B组 LEGACY 画面验证 + 退出清理** | 临时按钮注入逐个进入/退出 7 个旧画面；补旧主循环空闲 cleanupIdle，防外层 SELECT 跳出绕过 teardown 造成泄漏 | B16 | Build/Host/7 项 LEGACY 分配释放 trace/服务回归 | **完成(2026-12-19,div.55 `559bbb9`)**:修复 WPS 等未释放路径；7 项均观察到 alloc/free。证据 [`evidence/2026-12-19-div55-legacy-cleanup.md`](evidence/2026-12-19-div55-legacy-cleanup.md) |
| **B5 交付** | div.14 构建/tag/CI;BLE 证据;删 LAN 文档/官网描述 | B3/B4 | 0 failures;证据含原始输出 | **完成(2026-12-13)**:tag `v0.8.0-div.14`(交付版);手机验收后修缺陷并以 **`v0.8.0-div.15`** 重发(发送环 + 客户端重发 + danger 门控),证据 [`evidence/2026-12-13-div-delivery.md`](evidence/2026-12-13-div-delivery.md) / [`evidence/2026-12-13-div-phone-ble.md`](evidence/2026-12-13-div-phone-ble.md) |

#### 5.9.3 BLE 契约要点

- 设备名 `RF-Lab-DIV`;Service/RX/TX 用 RF-Lab 的 `5a3d0001/2/3-...`。
- JSON 行协议保持不变:`hello/state/event/ack/err/tool`;`hello.target="div"`。
- 输入 ≤512 B;输出 `MTU-3` 分块、末块带 `\n`;手机要求 MTU≥247,手表 23 B 兼容。
- state 1 Hz;事件环形缓冲;`cseq` 回显;`stop` 幂等;`danger` 仍需 `arm/confirm`。
- PIN 默认 `1234`,5 次错误断开;应用层,不是加密。
- 不做 BLE OTA;固件更新走 USB `div_flash.py`。

#### 5.9.4 风险与对策

| 风险 | 对策 |
|---|---|
| BLE 吞吐不够(12 KB hello/18 KB tools) | hello 保持紧凑;tools 强制分页 ≤12;state 不塞大数组;手机 MTU≥247 |
| 手表 MTU 23 导致状态延迟 | 手表只订阅精简 state/事件;必要时降频到 2 s |
| Android 前端改造成本 | 优先把同源控制台页面做成 APK 资产 + BLE fetch shim;原生面板后置 |
| `wifi.scan` 与 BLE 连接争射频 | 连接期间实测;失败则 BLE 连接时拒绝 scan 或默认禁用 |
| 失去 LAN 排障 | 保留 USB 串口救援;TFT 显示错误码;文档写清现场流程 |
| 无 BLE OTA | USB 更新;发布说明明确 |
| **CC1101 偶发 SPI 锁死**(2026-12-13 已定位,已加兜底) | 现象:某次会话后所有 CC1101 操作回 `CC1101 NO RESPONSE (miso timeout)`,**ESP32 复位无效、整机断电即恢复**。断电后复测 14 轮 capture/replay + 3 次 TXTEST 全部正常,复现不出 → 判为模块侧锁死而非软件确定性缺陷;已知**不是** nRF24 引起。已加兜底:`radioBringUp()` VERSION 读失败自动重来 2 次(分 tick 不阻塞),失败文案改为 `… after 3 tries - power-cycle the board if it persists`。**未解决:触发条件未知**;若再次出现,先断电确认,再考虑给模块加供电开关(硬件改动) |

#### 5.9.5 开放决策

1. Android DIV 面板:内嵌同源 Web 页面(BLE shim)还是原生 Compose/Java 重写?
2. Watch MVP 是否只做“状态 + 开始/停止 + 最近事件”,还是加工具列表?
3. `wifi.scan` 保留还是随 WiFi 栈一起删掉(可再省 RAM/Flash)?
4. BLE PIN 固定 `1234`,还是 App 首次连接时设置并存储(受 NVS 可靠性限制)?
5. 是否需要 BLE 绑定/配对作为后续安全项(当前只做应用层 PIN)?

#### 5.9.6 固件工程量实测与「停线清单」(2026-12-12)

**结论:不存在「重新开发固件」这件事。** DIV V2 固件 = 上游 v1.7.2 能力代码原样复用
(43,301 行)+ 自写薄层 9,509 行;自研占比约 **18%**,射频/协议/攻击类实现一行没重写。

| 口径 | 实测 | 取数方式 |
|---|---|---|
| 上游 v1.7.2 源码总量 | 47,872 行 | `/tmp/esp32div-src/ESP32-DIV-1.7.2`(`*.ino/*.cpp/*.h`) |
| 原样搬入 `firmware-div/src` | **25 个文件字节相同**,43,301 行 | `cmp` 逐文件;`wifi/bluetooth/subghz/ir/gps/rfid/ducky/icon.h` 等 |
| 对上游的改动 | 3 文件 **+71/−15 行** | `utils.cpp`(SD 1 MHz 补丁)、`bluetooth.cpp`(UUID/设备名)、`shared.h`(版本宏) |
| 上游 `ESP32-DIV.ino` | 4,629 行,仅 **+44/−2** | 只插我们的 shell 钩子,旧菜单逻辑保留 |
| 自写层 | **9,509 行 / 21 文件** | `div_*`(调度/服务/传输)+ `ui_*`(TFT 面板) |
| 自研占比 | **≈18%** | 9,509 + 130(改动)≈ 9,640 / 52,234 |

**为什么「直接用自带固件 + 手机遥控」不成立(证据)**:上游 `ESP32-DIV.ino` 无通用外部命令接口
——`Serial.readStringUntil` 只出现在 `bluetooth.cpp`(HID 输入透传)与 `utils.cpp`(10 字节诊断),
**无 BLE write 命令通道**;33 个 `case` 的触摸菜单是唯一入口。要外部控制就必须插控制面,
所以「薄层」不是过度设计,是最小必要改动。

**停线清单(明确不做,省工程量的地方)**

| 不做 | 理由 |
|---|---|
| 重写上游 `.ino` 菜单逻辑(169 KB 单文件,33 个 case 与功能耦合) | 回归成本最高;TFT 已由 `ui_shell`/`ui_tool` 重新组织,旧菜单只作 `OPEN LEGACY` 兜底 |
| 为设备再做第 7 个 TFT 专用面板 | 专用面板只在现场真用后追加(现 6 个覆盖高频工具),其余走通用面板 |
| 桥接**无硬件**的 10 个 LEGACY 工具(`rfid.*` 8 + `gps.*` 2) | `caps` 已判 `cap_missing`;开发即不可验资产 |
| 远程镜像/读屏/输入注入、全频段 SDR 瀑布 | 见 `docs/06` §1.3 与 §5.8.2 硬件限制 |
| 设备端 OTA / BLE OTA | USB `div_flash.py` 是唯一更新路径(ADR-004) |

**LEGACY 工具桥的真实拆分(49 描述符里 14 条不桥/范围外;div.51 桥了 subghz 2、BLE 5、NRF/ble.jammer 5、WiFi 10)**

| 分组 | 条数 | 处置 |
|---|---|---|
| BLE HID 键盘 | `ble.ducky` 1 | **范围外**:DIV 是 BLE-only 控制通道,HID 需独立 GAP 角色/配对并会与 RF-Lab 控制 GATT 冲突;脚本执行同时耦合 TFT;保留 LEGACY 入口 |
| 无硬件 | `rfid.*` 8、`gps.*` 2 | **范围外**:`caps` 已判 `cap_missing`,不桥 |
| 设备本地运维 | `tools.serial`、`tools.firmware_update`、`tools.touch_calib` 3 | **范围外**:走 TFT + USB,不进客户端契约 |
| 仍待桥 | 0 | 全部有硬件且可服务化的工具已接入 |

**UX 迭代的落点(关键结构)**:div.14 起操作逻辑只在**客户端**(Android/Watch 原生面板)与
**TFT 兜底**两层演进;固件只新增 `cmd` 语义,**不再为 UX 改固件**。客户端一次改动是编译级
迭代(分钟),固件一次改动要 USB 重烧 + 上机复验 —— 这是「操作逻辑不好用」唯一可持续的解法。

### 5.10 Flipper Zero 固件全量移植到 DIV(2026-12-19,**主路线**)

**目标**:尽可能全量吸收 Flipper Zero 的功能与交互。方案/硬件映射/门禁见
[`09-ref-flipper-port.md`](09-ref-flipper-port.md);代码起步在 `firmware-flipper/`
(overlay + patch + 脚本,上游 Flipper32 按 pin 拉取,不整包 vendored)。

**2026-12-19 范围拍板(操作者)**

1. **暂不外接模块**:NFC/125 kHz RFID/iButton/I2S 音频/第二按键/电池检测不在当前范围;
   当前板子没有的硬件能力,对应应用**从菜单移除**(不保留假入口/禁用按钮)。
2. **优先级**:板载稳定性与内存 > 已有功能闭环 > 其它;缺失硬件不阻塞板载目标。
3. **“完美”口径**:板上具备的能力按 Flipper 语义全量验证;无 PSRAM 下内存不足必须
   在启动应用前给出明确错误/降级,不能静默 OOM 或崩溃。

| 里程碑 | 交付 | 退出条件 | 状态 |
|---|---|---|---|
| **M0 脚手架** | 板级 header、ILI9341 `esp_lcd` 驱动、PCF8574 输入、SPI3 共享总线补丁、sdkconfig(无 PSRAM/16 MB 双 OTA/UART0)、构建脚本 entry、`flash_div.py` 备份/全量烧录闸门 | 沙箱 `apply.sh` 幂等;主机测试;目标对象可编译 | **完成(2026-12-19,未提交)**:`hw/esp32div-flipper`;ESP-IDF 5.4.1 全量构建通过;10 host tests OK;随后进入 M1 上机。证据 [`evidence/2026-12-19-flipper-port-m0.md`](evidence/2026-12-19-flipper-port-m0.md) |
| **M1 能开机** | 装 ESP-IDF 5.4.1;编译 `esp32div`;备份→重分区→烧录;ILI9341 出图;PCF 五键;SD 1 MHz | build 绿;app < 槽;启动无 panic;Desktop 可见;按键可用;SD 挂载 | **Device PARTIAL(2026-12-19;M2 已用原生 USB RPC 截屏确认 Desktop,实物屏仍待目视)**:原片 16 MiB 备份+verify OK;`flash-full` 重分区/烧录/verify OK;启动到 `All services started`(~3.0 s)无 panic;显示初始化/PCF/SD 1 MHz 挂载/BLE 广播日志通过;无 PSRAM 裁剪后空闲 heap 54–63 KB;整棵 `sdcard.zip` 3,825 文件已上传(20.8 min,CRC 校验通过);重启后 Desktop 加载 SD 动画 `L1_Painting_128x64`(空卡时回退 `L0_NoDb_128x51`),空闲 heap 71,140 B。**待验**:屏幕目视方向/颜色/帧率、PCF 五键与长按 Back、XPT2046 手势。证据 [`evidence/2026-12-19-flipper-port-m1-bringup.md`](evidence/2026-12-19-flipper-port-m1-bringup.md) |
| **M2 交互完整** | Back 映射取舍、方向/颜色/帧率、WS2812、SD 资产、Flipper 应用可达 | 桌面/设置/文件管理/SubGHz/IR 可达;30 min 稳定 | **进行中/Device PARTIAL(2026-12-19)**:第二 USB-C=原生 USB(USJ `303a:1001`→`qflipper\n`→composite `0483:5740`)RPC 打通;`div_rpc.py` 截屏流/按键注入/存储读写/`app_start`(Sub-GHz Read、Infrared、NRF24)通过;内存修复(动画 4 KiB 预算、BLE ~55.7 KiB 默认关、截屏流 OOM 防护);最终显示为横屏(天线在左)=TFT_eSPI rotation3(MADCTL MV\|MX\|MY\|BGR,320×240,312×156 居中);按键逻辑按 90° 重映射(`BOARD_INPUT_DPAD_ROTATE`);屏幕方向/颜色与 PCF 方向已由用户现场确认(固件 `114f9cef`);空闲 30 s 全白修正:V2 原理图 LEDK 经 R34 10R 旁路 GND,背光无法完全关断 → 改为休眠清黑 GRAM+暂停绘制(固件 `c9d6a1bd`,用户现场确认休眠黑屏/按键恢复);SD 时钟 1 MHz→20 MHz(IDF SDSPI 实测挂载/读写稳定,RPC 大文件读 56→~115 KiB/s,固件 `3e47e475`);XPT2046/长按 Back/蜂鸣器/WS2812 待现场确认;2026-12-20 自动项:无电池假 UI/死 wlan 入口裁剪、loader 菜单启动前释放 ~24 KB、启动前 OOM 预检弹窗、21 个内置应用扫测、BLE 关闭释放协议栈;首轮 30 min soak 在 1298 s 暴露 JS Runner 退出视图 UAF(js_app_free 先释放后摘除 ViewDispatcher view),修复为先 remove_view 再释放后 80 轮 JS 专项 + 终版 30 min soak + heap floor 通过(`furi_esp32.bin` 终版 sha256 `4fb52f2c…f458`,修前 `1d03b912…f510`)。证据 [`evidence/2026-12-20-flipper-p0-scope-memory.md`](evidence/2026-12-20-flipper-p0-scope-memory.md)、[`evidence/2026-12-20-flipper-p0-soak30.md`](evidence/2026-12-20-flipper-p0-soak30.md)、[`evidence/2026-12-19-flipper-port-m2-usb-rpc.md`](evidence/2026-12-19-flipper-port-m2-usb-rpc.md)、[`evidence/2026-12-19-flipper-display-sleep.md`](evidence/2026-12-19-flipper-display-sleep.md)、[`evidence/2026-12-19-flipper-sd-20mhz.md`](evidence/2026-12-19-flipper-sd-20mhz.md) |
| **M3 射频与网络** | CC1101/IR/NRF24 #1/BLE/WiFi + heap soak | 315/433.92 空口闭环;BLE 连接;heap 最低水位记录 | **进行中(2026-12-19)**:Sub-GHz Princeton 固定码 315/433.92 与 C3 YS-RF34DL 双向互测通过(两组码各 6–7 帧解码,RPC TX→C3 RX id=1/21/2/22);修复 RMT TX payload 非内部 RAM(`tx_marker` flash const→DRAM);补测 GUI Saved 回放(双频段)、Frequency Analyzer(双频段)、Read RAW 抓取/保存/回放(315)通过;RF Spectrum 无 PSRAM 下报错不可用(仅从 SPIRAM 分配 fb/wf);其它协议/TPMS/多键/IR 空口/BLE 配对/WiFi 应用未测。2026-12-20:RF Spectrum 改内部 RAM 条带渲染通过(启动/首扫/BACK 回菜单);Playlist(433+315)被 C3 收到 id=1/21;Jammer 启停;Bruteforce 菜单;NRF24 #1 三模块 CSN 去选通后 probe/频谱柱通过、IR 回归通过;Read RAW 433.92 捕获/保存/回放通过(C3 回放 id=1 433M 5555034B);JS Runner 退出 UAF 修复后 80 轮专项 + 30 min soak 通过;round2:无 PSRAM `wlan` 裁剪后真实 STA 扫描 14 AP(3 轮退出堆稳定 65,632 B)、NRF24 #2↔#3 双向 20/20 包(ch76/1Mbps/PA_MIN)、BruteForce PT2262 433M 发射 C3 收 8 帧、USB-Storage 主机只读挂载、BadUSB HID `rflab` 捕获、U2F `0483:5741` INIT/PING 通过(终版 `9296fd23…21eb`)。证据 [`evidence/2026-12-19-flipper-rf-c3-mutual.md`](evidence/2026-12-19-flipper-rf-c3-mutual.md)、[`evidence/2026-12-19-flipper-rf-c3-followup.md`](evidence/2026-12-19-flipper-rf-c3-followup.md)、[`evidence/2026-12-20-flipper-p0-scope-memory.md`](evidence/2026-12-20-flipper-p0-scope-memory.md)、[`evidence/2026-12-20-flipper-readraw-433.md`](evidence/2026-12-20-flipper-readraw-433.md)、[`evidence/2026-12-20-flipper-wlan-nopsram.md`](evidence/2026-12-20-flipper-wlan-nopsram.md)、[`evidence/2026-12-20-flipper-nrf24-loop.md`](evidence/2026-12-20-flipper-nrf24-loop.md)、[`evidence/2026-12-20-flipper-usb-host.md`](evidence/2026-12-20-flipper-usb-host.md)、[`evidence/2026-12-20-flipper-subghz-bruteforce.md`](evidence/2026-12-20-flipper-subghz-bruteforce.md);2026-12-20 round3(C3 对端):BLE Walk 连接 C3 GATT 3 services / BLE Spam Apple Device Popup 172 包被 C3 扫描器空口捕获 164 条(27/27 Apple device ID)/ Flipper BLE 串口广播 `Flipper Spark` UUID 0x3080 捕获 / `wlan` STA 连接 C3 AP(WPA2,IP 192.168.4.2);修 no-PSRAM BLE 启动 OOM 崩溃(延迟视图/跳 SD UUID/64 KiB 预检/loader 阈值)与 controller `INITED` deinit ~30 KiB 泄漏,同一启动 2 轮 Spam+Walk 退出 free 82,988 B 稳定;终版 `86a01555…ced4`(3,007,744 B),证据 [`evidence/2026-12-20-flipper-ble-c3.md`](evidence/2026-12-20-flipper-ble-c3.md)、[`evidence/2026-12-20-flipper-capability-matrix-r3.md`](evidence/2026-12-20-flipper-capability-matrix-r3.md);2026-12-20 round4(固件 `b8f8dff4…09c7`,3,007,088 B):BLE HID(BadUSB BLE→C3 ESP-HID,自定义 `DIV-HID3` 广播,LE SC NC 配对 `sec_level=0x4`,15 条 HIDIN 报告 `rflab`+Enter;限制:RPC/bridge 活跃时堆不足配对超时 `0x66`,需关 RPC;修 GATT 属性表上限/BadUSB 延迟视图/BLE 停栈泄漏);BLE Spam 10 攻击(Apple Popup/Action/NotYourDevice、FastPair、SwiftPair、Samsung Buds/Watch、Xiaomi、Pair Spam、Pair Rickroll)被 C3 NimBLE 扫描器空口捕获;WiFi SSID Spam(`Frames 1101`,C3 30 s 149 假 SSID/402 beacon)、定向 Deauth(长按 OK ~5 s,DIV `frames=1942`,C3 `deauth=963/disassoc=961`)、Evil Portal(192.168.4.1 AP/DHCP→192.168.4.2、DNS hijack、GET 3,843 B 完整、POST 捕获 `lab@test.local / ***` 并回 3,814 B、探针 302);修 no-PSRAM Evil Portal DNS cache/RTCRAM 栈/raw-socket HTTP(DMA 堆耗尽导致 DHCP/TCP 无响应)+ RPC 截屏流低堆 guard + SDUP lazy RX ring 回归;C3 备份恢复 verify OK;证据 [`evidence/2026-12-20-flipper-blehid-wifi-spam.md`](evidence/2026-12-20-flipper-blehid-wifi-spam.md)、[`evidence/2026-12-20-flipper-capability-matrix-r4.md`](evidence/2026-12-20-flipper-capability-matrix-r4.md) |
| **M4 外设补全** | XPT2046(已由 M2 驱动,待校准)、PN532/ST25R3916、I²S DAC、iButton、RDM6300 | 各模块单独上机证据;未接模块明确不可用 | **暂缓(2026-12-19 拍板:暂时不外接模块;缺失硬件应用从菜单移除)** |
| **M5(可选)硬件改造** | ~~原生 USB 改线~~(M2 已发现第二 USB-C 为原生 USB,无需改线)、第二按键、IP5306 | BadUSB/U2F/USB MSC 上机;回滚原片流程保持可用 | **不在当前范围(2026-12-19 拍板:不改板)** |

**边界**:M1 前必须整片备份并验证可回滚;`firmware-div` 保留作 LEGACY/回滚;
`master` C3 不引入 GPL-3.0;公开分发前满足 GPL-3.0 并解决 RF24 × arduinoFFT 冲突。

**主路线当前队列(2026-12-19 拍板;唯一执行队列)**

| 阶段 | 任务 | 通过标准 | 状态 |
|---|---|---|---|
| **P0 / M2 收尾** | ① XPT2046 实机校准(轴/阈值/手势);② 长按 SELECT=Back、PCF 五键与屏幕方向回归;③ 蜂鸣器/WS2812;④ 桌面/设置/文件浏览器/Sub-GHz 30 min soak + heap 最低水位;⑤ 全量能力矩阵(main 19 + system 6 逐项 works/partial/no-HW/unverified) | 每项 Device 原始证据;矩阵经操作者确认;30 min 无 panic/OOM;记录 heap floor | **自动项完成(2026-12-20)**:④首轮 30 min soak 在 1298 s 发现 JS Runner 退出 UAF 并修复,80 轮 JS 专项 + 终版 30 min soak+heap floor 通过;⑤能力矩阵初稿完成(待操作者确认);另完成无电池/死 wlan 入口裁剪、OOM 预检弹窗、loader 菜单释放 ~24 KB、BLE 关栈释放、21 应用扫测;证据 [`evidence/2026-12-20-flipper-p0-scope-memory.md`](evidence/2026-12-20-flipper-p0-scope-memory.md)、[`evidence/2026-12-20-flipper-p0-soak30.md`](evidence/2026-12-20-flipper-p0-soak30.md)、[`evidence/2026-12-20-flipper-capability-matrix.md`](evidence/2026-12-20-flipper-capability-matrix.md)。人工项:①②③待下一批现场确认 |
| **P1 / M3 板载闭环** | Sub-GHz 剩余协议/Playlist/Jammer/Bruteforce/TPMS/多键遥控/Read RAW 433.92(已完成);RF Spectrum 改内部 RAM 或明确容量;IR 学习/发送/通用库;NRF24 #1 空口;BLE 配对/串口;WiFi(无 PSRAM 裁剪与 SD 流式);USB BadUSB/U2F/MSC;GPIO/游戏/streaming 内存验证 | 能力矩阵所有“板上具备”行有 Device 证据;分类 30 min soak;无静默 OOM,内存不足有明确提示;对端(C3/手机/PC/NRF)证据 | **进行中(2026-12-20;round3)**:已过 RF Spectrum 内部 RAM、Playlist(433/315→C3 id1/21)、Jammer 启停、Bruteforce 发射(PT2262 433M→C3 8 帧变化码)、Read RAW 433.92、NRF24 #1 probe+频谱与 #2↔#3 空口环路(20/20 双向)、USB-Storage 主机只读挂载、BadUSB HID 键盘报告、U2F 枚举+INIT/PING、`wlan` 无 PSRAM 裁剪+STA 扫描(14 AP,3 轮无泄漏);round3(C3 对端)新增:BLE Walk 扫描/连接 C3 GATT(3 services,MTU 200)、BLE Spam Apple Device Popup 空口被 C3 扫描器捕获(172 包/164 条/27 device ID)、Flipper BLE 串口广播(UUID 0x3080)捕获、`wlan` STA 连接 C3 AP(WPA2,192.168.4.2),并修 BLE OOM 崩溃与 controller deinit 泄漏(2 轮 Spam+Walk 退出 free 82,988 B 稳定);round4(C3 对端)新增:BLE HID(BadUSB BLE→C3 ESP-HID 15 条报告;需关 RPC 配对)、BLE Spam 10 攻击空口捕获、SSID Spam(C3 149 假 SSID)、定向 Deauth(DIV 1942 帧/C3 963+961)、Evil Portal(DHCP/DNS/GET/POST 捕获;修 DMA 堆耗尽);仍待:Sub-GHz 其它协议/TPMS/多键/Jammer 实效、IR 空口、BLE 手机/PC 配对与串口数据交互、Ble Spam Walk/Auto Walk/Tracker/Airoha RACE、`wlan` Smart Deauth/Deauth All/SAE Flood/Handshake/ARP/端口扫描/WebFS 传输/OTA/掉线回退、Evil Portal Router verify/Karma/Bridge/真机 captive portal、BadUSB 真实桌面注入、U2F REGISTER/AUTHENTICATE、USB-Storage 写入;round5 WIP(2026-12-20,当前设备固件仍为 round4 `b8f8dff4…09c7`,候选修复仅入沙箱/补丁未构建):已验 BLE Walk(GATT 读写/MTU200)、Auto Walk(CSV)、Tracker 5 类+Geiger、ARP 网络扫描、端口扫描 80 OPEN;定位 RACE UUID 常量错/Handshake 零抓包/Smart Deauth no-PSRAM wifi_init OOM/WebFS DMA 堆失败;待构建烧录后重测并继续 Deauth All/SAE Flood/Router verify/Karma/Bridge/option114/OTA/STA 回退;证据 [`evidence/2026-12-20-flipper-round5-wip.md`](evidence/2026-12-20-flipper-round5-wip.md) |
| **P1.5 / M3 硬件反馈(2026-12-20 新增规划)** | 利用 ESP32-DIV V2 板载硬件做状态/信号反馈:① WS2812 RGB(GPIO1,实测 4 颗链)接收/发射/信号强度条指示;② GPIO2 无源蜂鸣器提示音(可静音);③ ILI9341 彩屏统一 RSSI/信号强度条与状态提示;④ 设置项(模式/亮度/蜂鸣器)持久化 | 物理 LED/蜂鸣器实测;Sub-GHz/NRF24/BLE/WiFi/IR 等主要收发场景有 LED 与屏幕信号反馈;休眠/锁屏自动熄灭;无 PSRAM 下零额外常驻堆、非阻塞、30 min soak 无回退 | **真机部分验证(2026-12-26;Build/Host PASS,Device PARTIAL)**:`hw_feedback` 统一层(静态 100 ms timer、无堆/新任务、notification 让出/恢复 WS2812、休眠/静音)、Sub-GHz/NRF24/IR/BLE/WiFi hook 与 OOM 红色事件、4 柱屏幕 RSSI 条/dBm、Sound & Display 三设置持久化;发现板载为 **4 颗 WS2812 链**并改为逐像素信号条(前 N 颗);终版镜像 3,051,264 B `9deb7657…4af4`、host 26 tests OK;真机已确认设置中文显示/保存/重启持久化、NRF24 自检 LED+蜂鸣器、Off 静音/熄灭、4 颗红灯/条状变化/环境灯回红、BLE/WiFi/Sub-GHz 截屏与 Smart Deauth scan 无 OOM;C3 未接入故空口/蓝牙/WiFi 攻击/IR 与 30 min soak 待验,证据 [`evidence/2026-12-26-flipper-hardware-feedback.md`](evidence/2026-12-26-flipper-hardware-feedback.md) |
| **P1.6 / 中文界面(2026-12-25 用户要求)** | 在现有 Flipper32 移植固件里做简体中文界面:显示层字典 + 编译期 CJK 子集字库,overlay+patch 接入,不动上游英文源码;固定中文,无运行时切换(用户拍板);核心壳 + 主应用分批 | **Build**:`build_div.sh` 通过并记录镜像增量;**Host**:`test_zh_l10n.py` 全绿、生成器 `--check` OK;**Device**:RPC 截屏逐页确认中文显示/布局/导航正确、无方块/溢出、heap 无新增常驻分配;动态串与漏译有清单 | **实施中(2026-12-26;Build/Host PASS,Device 部分)**:方案/文件/边界见 [`10-zh-localization.md`](10-zh-localization.md);829 条静态词条(含硬件反馈 10 条)/547 字形已编入,中文显示层单独基线 3,045,696 B(+38,224 B,48% 槽),host 26 tests OK(含 zh 4),`apply.sh` 幂等;设备已接入,本轮截屏确认主菜单/Sound & Display 中文标签;全量页面/布局/动态串/heap/剩余页面/Notice 待做;证据 [`evidence/2026-12-26-flipper-zh-localization.md`](evidence/2026-12-26-flipper-zh-localization.md) |
| **P2 / M4 外设** | 外接 NFC/125 kHz/iButton/I2S/按键/电池 | — | **2026-12-19 拍板暂不做;不写入当前范围** |
| **P3 / M5 生态与发布** | FAP 按 Xtensa 重编与 mJS 绑定;固件更新/SD 更新/双槽回滚;资产(.sub/.ir/.nfc/.rfid/.ibtn);UX 缩放/字体/5 键导航;72 h 老化;GPL-3.0/第三方 Notice/可复现构建 | 外部 FAP 示例可跑;更新/回滚实测;72 h 无 panic;发布包有源码/Notice/SHA-256 | 待做 |

当前设备固件:`furi_esp32.bin` **3,007,744 B / `0x2DE500`(48.31%)**,sha256
`86a01555587420ba0ef41d996318f70d7fb60f7191098f82c5aa4235e42bced4`(2026-12-20 round 3 终版:
在 round 2 `9296fd23…21eb`(3,007,904 B)之上加入 no-PSRAM BLE 修复:BLE Spam 场景延迟视图/
no-PSRAM 跳过 SD UUID 表/64 KiB BLE 堆预检(`ble_walk_hal`/`ble_spam_hal`/`btshim`)/
`LOADER_MIN_BLE_SPAM 64 KiB`、controller `INITED` 时 deinit 修复 ~30 KiB 泄漏;wlan/U2F/NRF24
自检/BadUSB bench 等 round 2 能力不变)。round2 30 min soak 通过(1808.3 s / 196 轮 / 392 次启动 /
49 次菜单检查,RPC 失败 0、短截屏 0、日志错误 0,heap 启动最低 83,032 / 停止最低 78,088 B),见
[`evidence/2026-12-20-flipper-round2-soak30.md`](evidence/2026-12-20-flipper-round2-soak30.md);
round 3 C3 对端 BLE/WiFi 互测与 2 轮 BLE 生命周期回归见
[`evidence/2026-12-20-flipper-ble-c3.md`](evidence/2026-12-20-flipper-ble-c3.md)。
主路线证据见 `docs/evidence/2026-12-19-flipper-*` 与 `docs/evidence/2026-12-20-flipper-*`。

**2026-12-20 round 5 WIP(进度存档)**:3 处候选修复(RACE UUID、Handshake 信道重设、Smart Deauth no-PSRAM 内存)已随 2026-12-26 镜像烧录;Smart Deauth scan 本轮真机验证无 OOM(3,375 ms,Ch1–Ch11 RSSI 记录),RACE 与 Handshake 仍需 C3 对端复测,详见 [`evidence/2026-12-20-flipper-round5-wip.md`](evidence/2026-12-20-flipper-round5-wip.md)。C3 备份在 `~/DSH/Dev/rf-lab/div-backups/c3-pre-round5-2026-12-20.bin`,探针源码/脚本在 `~/DSH/Dev/rf-lab/div-flipper-artifacts/c3-probes-2026-12-20/`。

#### 板载硬件反馈利用规划（2026-12-20 规划；2026-12-26 实施中）

**实施进展（2026-12-26，含真机部分验证）**：H1–H4 代码、overlay 文件与
`0001-esp32div-board.patch` 已落地并构建通过（含 0002 中文显示层）：
`components/notification/hw_feedback.{c,h}`（静态 100 ms FreeRTOS timer、无堆/新任务、
原子状态、WS2812 suspend/关机/notification 所有权协调、蜂鸣器非阻塞获取与 Stealth
静音、SD `.int/.hw_feedback.settings` 持久化）、`components/gui/hw_feedback_ui.h`
（4 柱 RSSI/能量条）、Sub-GHz/NRF24/IR/BLE/WiFi 活动 hook 与 Loader OOM 红色事件；
屏幕在 WLAN/BLE 列表、NRF24 频谱（峰值 `Pk`）、Sub-GHz FA/Read RAW 增加 RSSI 条或
dB/dBm；Sound & Display 新增 Feedback LED/Level/Buzzer（默认 Both/Low/Off）及 10 条
中文词条。真机阶段发现板载是 **4 颗 WS2812 级联**（原板级 count=1 只亮 1 颗），已改为
`BOARD_WS2812_LED_COUNT 4` 并按 RSSI/能量点亮前 N 颗；另修正 WLAN SSID 截断对 UTF-8
的处理。终版镜像 `3,051,264 B`（`0x2E8F00`,48% 槽,sha256 `9deb7657…4af4`,+5,568 B vs
中文基线）,host **26 tests OK**,补丁在干净上游 pin 上依次 0001+0002+overlay 应用通过；
真机已验：启动识别 4 颗 LED、设置页中文显示/保存/重启持久化、NRF24 自检 LED+蜂鸣器、
Off 不亮不响、4 颗红灯/信号条变化/环境灯恢复、BLE/WiFi/Sub-GHz 截屏与 NRF24/Smart
Deauth scan 无 OOM；**C3 未接入，空口收发/BLE Spam/WiFi 发射/IR 的 LED 及 30 min soak
仍未验**（本轮 300 s soak 结果见证据）。
证据 [`evidence/2026-12-26-flipper-hardware-feedback.md`](evidence/2026-12-26-flipper-hardware-feedback.md)。

**可用硬件（当前板级）**：WS2812 RGB ×4 级联（GPIO1，`BOARD_HAS_RGB_LED=1`，2026-12-26 现场确认 4 颗、RMT DMA 驱动）、无源蜂鸣器（GPIO2，`furi_hal_speaker` 蜂鸣器分支，现场确认可响）、ILI9341 320×240 彩屏（128×64 UI 等比居中）、PCF8574 五键 + XPT2046、CC1101（Sub-GHz，含 RSSI）、NRF24L01 #1、IR TX/RX。

**目标**：把“收到信号/正在发射/信号强弱/错误/状态”做成不盯屏也能感知的反馈；同时在屏幕上统一显示信号强度条/数值。不增加常驻任务和常驻堆，不影响无 PSRAM 下的应用启动与收发时序。

**拆解与验收**：

1. **统一硬件反馈层（H1）**
   - 复用现有 `furi_hal_light`（WS2812 4 颗链，逐像素）与 `furi_hal_speaker`（蜂鸣器），不新开常驻任务/大缓冲；更新只在应用 tick 或事件回调里限频（建议 LED ≤10–20 Hz、仅变化时刷 RMT），避免阻塞 CC1101/NRF24/IR/WiFi 收发回调。
   - 尊重现有限制：锁屏/熄屏/浅睡 suspend、关机黑帧、通知服务对 LED 的所有权要协调，不能互相抢写或休眠时误点亮。
   - 规范状态语义：接收闪绿/按 RSSI 变色、发射闪蓝、错误/低内存闪红、空闲熄灯或低亮呼吸；蜂鸣器默认关闭或仅提示音，可单独静音。
   - 验收：实机确认 WS2812 红/绿/蓝/灭、亮度档位、休眠熄灭；蜂鸣器响/静音；无额外堆泄漏。

2. **接收/发射活动指示（H2）**
   - Sub-GHz：`Read`/`Read RAW`/`Frequency Analyzer`/协议接收按帧或按 RSSI 阈值闪烁/点亮；`Saved` 回放与 Bruteforce 发射时闪蓝；信号消失后约 1 s 内衰减/熄灭。
   - NRF24：扫描/捕获/自检收包时 LED 活动（NRF24 只有 RPD/能量指示，不伪造精确 RSSI）；IR：学习/接收时按包头/边沿闪灯（需外部 IR 源时验证）。
   - BLE：Walk/Tracker/RACE/Spam 扫描或连接活动闪灯，LED 颜色/亮度跟随选中或最强信号 RSSI；WiFi：扫描/Deauth/SSID Spam/Smart Deauth 监控或发送时活动提示（WiFi RSSI 可用）。
   - 验收：C3 315/433.92 发射时 DIV Sub-GHz 接收与回放 LED 行为；NRF24 自检双向；BLE 5 类 Tracker 广告和 WiFi AP RSSI 场景；屏幕/串口记录与物理观察一致。

3. **屏幕信号强度显示（H3）**
   - 统一 RSSI/信号强度条：`wlan` 扫描列表（当前只显示锁图标，补 RSSI 数值/条）、`WiFi Live Scan`/Smart Deauth/Deauth 目标、BLE Walk/Tracker/RACE 列表（已有数字可加条/颜色语义）、NRF24 与 Sub-GHz 视图（现有 RSSI 图保留并补清晰 dBm/强度分级）。
   - 保留 Flipper 128×64 交互风格，只画小条形/像素，不增加大帧缓冲；读数来自各 radio 现有 RSSI/能量值，不能编造。
   - 验收：同一信号源近/中/远三档 RSSI 数值与条形/LED 颜色单调对应；无信号时显示空/`--`；5 键导航与既有页面不重叠/不卡顿。

4. **设置与持久化（H4）**
   - 新增设置（建议在 Settings/Notifications 下，或 Flipper 设置内独立“硬件反馈”页）：LED 模式（Off/Activity/Signal/Both）、亮度（低/中/高）、蜂鸣器模式（Off/提示音/信号音）、信号反馈阈值/衰减时间是否需要暴露；配置存 SD，重启保留。
   - 默认：LED Activity+Signal 低亮度、蜂鸣器 Off；电池缺失不显示虚假电量。
   - 验收：切换/重启后生效；Off 时 LED 全灭、蜂鸣器不响；设置页可读、可保存、不引入 OOM。

5. **验证与回归（H5）**
   - 逐项写 `docs/evidence/YYYY-MM-DD-flipper-hardware-feedback.md`（物理观察照片/视频或用户确认 + 串口/屏幕日志）。
   - 记录开启/关闭反馈前后 `free heap`、`largest block`、帧时间/吞吐；30 min soak 与旧固件对比，无 panic/OOM/看门狗/误熄灭。
   - 不修改旧证据数值；未实测项保留在能力矩阵 Unverified。

**约束**：无 PSRAM 优先；不得通过新增 malloc 常驻或提高任务栈来实现；`furi_hal_light` 的 RMT 刷新不应在 radio 高压收发路径中高频调用；任何新设置/状态机需保证休眠与低内存错误路径安全。

## 7. 验收与证据模板

每个上机任务至少留一个 `docs/evidence/YYYY-MM-DD-<topic>.md`,包含:

```text
## Build
命令:
产物/大小/sha256:

## Host
命令:
checks/失败数:

## Device
固件 build= / ui=:
设备/手机/浏览器:
命令与原始输出:
观察(接收器/学习遥控器/屏幕):
重复次数与失败:

## Unverified
明确没做的项:
```

射频项的通过标准写「次数/比例/条件」,不写「正常」;UI 项写视口/浏览器/console;
BLE 项写手机型号/Android 版本/PIN 结果。**没有原始输出的「已确认」不算证据。**

## 8. 文档关系

| 文档 | 角色 |
|---|---|
| 本文件 | **测试债务 + 版本计划**的唯一所有者 |
| [`00-mvp.md`](00-mvp.md) | 射频/命令规格与 AC-1..AC-26 |
| [`01-ui.md`](01-ui.md) | UI/BLE/OTA/APP 规格与 UI-1..UI-27(含 §3.4.1 一键更新规划) |
| [`evidence/`](evidence/) | 实测事实;新结果写新文件 |
| [`../README.md`](../README.md) | 对外状态摘要;必须链接本文件,不另维护第二份清单 |
| `firmware/` / `android/` / `uconsole/` README | 组件构建/排障;未验证项只留摘要并链接本文件 |

> 新增测试项先加到本文件,再改组件 README;不要在四处各写一份「未验证」。
