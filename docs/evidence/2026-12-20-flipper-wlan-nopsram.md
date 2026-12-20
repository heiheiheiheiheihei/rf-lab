# 2026-12-20 · Flipper 移植:无 PSRAM 的 `wlan` 应用裁剪与 WiFi 扫描闭环

关联:[`../09-ref-flipper-port.md`](../09-ref-flipper-port.md) ·
[`2026-12-20-flipper-capability-matrix-r2.md`](2026-12-20-flipper-capability-matrix-r2.md) ·
[`2026-12-20-flipper-p0-scope-memory.md`](2026-12-20-flipper-p0-scope-memory.md)

状态:**Device PASS(基础 Wi-Fi 扫描/入口)**。终版固件 `9296fd23…21eb`
(3,007,904 B / `0x2DE5A0`,48.31% of `0x5F0000` 槽)。`BOARD_HAS_WLAN_APP 1` 重新编入
`wlan` 应用(并移除 `fam_config.py` 的 no-PSRAM 排除),在无 PSRAM 的 ESP32-DIV V2 上
`WiFi → Select Wifi` 触发真实 STA 扫描并列出周边 AP(14 个,含 `Mark` 与 `RF-Lab-1B59`);
连续 3 轮打开/扫描/退出无崩溃、无逐轮泄漏,退出堆稳定在 65,632 B。Web-Filesystem 与
Update Firmware 参数入口可正常打开/退出。未验:连接(需密码)、攻击场景、WebFS 实际
传输、固件下载更新。

## 为什么需要裁剪

未裁剪的 `wlan` 在无 PSRAM 构建增加约 97 KB `.dram0.bss`,启动动态分配约 64 KB,
`esp_wifi_init` 在 `wifi_nvs_load` / 静态 RX 缓冲分配处返回 `ESP_ERR_NO_MEM`。本轮做了
两层收敛(改动都在补丁/overlay 中):

1. **静态→按需堆 / 延迟视图**(主要节省静态 BSS 与启动堆):
   - 全部功能 View 改为 `wlan_app_ensure_view()` 进入场景时分配,`wlan_app_free` 只释放已分配;
   - `scene_live_creds` / `live_scan` / `deauth_all` / `sae_flood` / `port_scanner` /
     `smb_scan` / `androidtv_scan` / `airprint_hijack_scan` / `smart_deauth` 的大快照/数组
     改堆分配并随场景生命周期释放;
   - `wlan_evil_portal.c` 的 DNS 缓存(20 KB)、`wlan_live_scanner.c` 的 AP 表、
     `wlan_smart_deauth.c` 的通道表、`wlan_airsnitch.c` 的探测表、`wlan_netcut.c` 的转发
     缓冲、`wlan_html_inject.c` 的 flow/payload/render 缓存、`wlan_mitm_server.c` 的
     渲染缓冲改为生命周期内堆分配;
   - `BOARD_WLAN_NO_PSRAM` 下收紧表项上限(AP/设备/凭证环/端口列表等),并给 `Connect`
     扫描 worker 加内部 RAM 回退;任务栈仍优先 `MALLOC_CAP_SPIRAM`,无 PSRAM 时回落内部 RAM。
2. **WiFi 驱动缓冲最小化**:`wlan_hal.c` / `wlan_evil_portal.c` / `wlan_webfs.c` 的
   `wifi_init_config_t` 统一收紧为 `static_rx=2, dynamic_rx=2, dynamic_tx=2,
   rx_mgmt_buf_num=1, mgmt_sbuf_num=6, cache_tx_buf_num=0`;`sdkconfig.defaults.esp32div`
   同步;`WLAN_CMD_QUEUE_DEPTH` 在 no-PSRAM 下 32→8;loader 增加
   `LOADER_MIN_WLAN = 40 KiB` 预检(不足在启动前弹 `Out of Memory`,不加载到一半失败)。

## 实测结果

原始 UART 日志:[`2026-12-20-flipper-wlan-nopsram.log`](2026-12-20-flipper-wlan-nopsram.log)。
截图:[主菜单](2026-12-20-flipper-wlan-main.png)、
[扫描结果 14 AP](2026-12-20-flipper-wlan-scan.png)、
[Web-Filesystem 入口](2026-12-20-flipper-wlan-webfs.png)、
[Update Firmware → 扫描列表](2026-12-20-flipper-wlan-update-scan.png)、
[锁屏菜单](2026-12-20-flipper-lockmenu-wlan.png)。

1. **RPC 启动/退出**:`app_start("wlan")` → `WiFi` 界面 → 返回桌面,`App returned: 0`,无
   panic/OOM;RPC 截屏流全程可用。
2. **真实扫描**:进入 `Select Wifi`,日志依次:
   - `WlanHal: Worker started`;
   - `WlanHal: pre-init heap: int_free=33424 int_largest=24576 dma_largest=24576`;
   - `wifi:Init static rx buffer num: 2` / `dynamic rx buffer num: 2` / `dynamic tx buffer num: 2`;
   - `wifi:mode : sta (80:45:6b:43:c1:e4)`;
   - `WlanHal: WiFi started (STA)`;
   - 界面列出 14 个网络(`Networks 14`,`Mark` 等);RPC 截屏流期间最低 free **6,660 B**
     (第 2/3 轮 6,068 B),无错误;
   - 退出时 `WlanHal: WiFi stopped` → `Application stopped. Free heap: 65632`,RPC `ping` 正常。
3. **3 轮连续循环**:每轮 `app_start wlan → Select Wifi 扫描 → 返回桌面`:
   - 退出后 free heap 三轮均为 **65,632 B**(无逐轮泄漏);
   - 首次打开后常驻的 WlanHal worker/队列 + netif/TCPIP 等一次性占用约 18.5 KB
     (session-open 84,180 → 退出 65,632),后续轮次 pre-init heap 33.5K→32.7K 稳定,
     `dma_largest` 24,576→6,400 B 仍能完成 `esp_wifi_init`。
4. **入口参数流程**:
   - `app_start("wlan","webfs")` → `Web-Filesystem / Select Wifi / Dedicated AP` 页面,
     退出 0,free 83,192 B;
   - `app_start("wlan","update")` → 进入扫描列表(13 个 AP,`Mark` 等),退出 0,
     `WiFi stopped`,free 65,600 B。
5. **旧失败对照**:裁剪前 `wifi_nvs_load: no mem` / `malloc buffer fail` / `ESP_ERR_NO_MEM`;
   本轮在相同 RPC 会话与截屏流压力下完成 `esp_wifi_init` + STA scan,无 panic。

## 边界

- **仅验证 WiFi 扫描与入口 UI**;没有可用 Wi-Fi 密码,未做 STA 连接/DHCP/WebFS 文件传输/
  OTA 下载;未做抓包、Deauth、手握手、Evil Portal、SAE Flood、Smart Deauth 等攻击场景
  (这些路径已按需分配/失败返回,其中部分场景的 WiFi 初始化在裁剪后仍可能因堆不足而
  优雅失败,未逐一上机)。
- 内存很紧:带 qFlipper RPC 截屏流时运行中最低约 6 KB free;无 RPC 时余量更大,但未单独
  量测;若同时开 BLE 或大应用,loader 的 40 KiB 预检会先拒绝启动 `wlan`。
- WiFi 扫描结果只证明 STA 能收周边 AP(2.4G 频段,包括 C3 的 `RF-Lab-1B59`/`Mark`);
  未做连接后的局域网吞吐/延迟测试。
