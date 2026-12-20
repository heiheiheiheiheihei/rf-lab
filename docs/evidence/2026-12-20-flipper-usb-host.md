# 2026-12-20 · Flipper 移植:USB 主机侧闭环(USB-Storage / BadUSB / U2F)

关联:[`../09-ref-flipper-port.md`](../09-ref-flipper-port.md) ·
[`2026-12-20-flipper-capability-matrix-r2.md`](2026-12-20-flipper-capability-matrix-r2.md) ·
[`2026-12-20-flipper-p0-scope-memory.md`](2026-12-20-flipper-p0-scope-memory.md)

状态:**Device PASS(主机侧基础路径)**。终版固件 `9296fd23…21eb`
(3,007,904 B / `0x2DE5A0`;相对上一版增加 `wlan`、U2F 应用与 BadUSB bench 参数)。
在同一台 Linux 主机上通过原生 USB(ESP32-S3 OTG)验证:

- **USB-Storage**:锁屏菜单进入后主机枚举出 `Flipper ESP32 SD-Card`(15.9 GB / 14.8 GiB),
  分区 `/dev/sdb1` 只读挂载成功,读回 RPC 预先写入的标记文件内容一致;复位后设备返回
  qFlipper RPC、标记文件仍在。
- **BadUSB**:写入 SD 的 Duckyscript(`DELAY 6000` + `STRING rflab`)经
  `app_start("bad_usb","run:<path>")` 自动运行;设备枚举为 `046d:c529` HID 键盘,
  `usbhid-dump` 捕获到 `r f l a b` 的按键按下/抬起报告(未向主机桌面注入按键)。
- **U2F**:启用 `u2f` 应用后启动,设备枚举为 `0483:5741`(HID `iInterface U2F`),
  `hidraw` 发送 U2F HID **INIT** 与 **PING**:INIT 返回 nonce 回显、分配 channel CID
  `0x1c944f96`、protocol ver 2 / device ver 1.0.1 / caps 0x1(wink),PING 原样回显
  `hello`;复位后 RPC 正常。

未验:USB-Storage 主机写入 / 热拔出;BadUSB 向真实前台窗口注入与 BLE HID 接口;
U2F REGISTER/AUTHENTICATE 用户确认流(需浏览器/客户端 + 物理确认);Windows/macOS 主机。

## 1. USB-Storage(锁屏菜单 → 主机挂载)

原始记录:[`2026-12-20-flipper-usbmsc.txt`](2026-12-20-flipper-usbmsc.txt)、
[`2026-12-20-flipper-usbmsc.log`](2026-12-20-flipper-usbmsc.log)、
[锁屏菜单选中](2026-12-20-flipper-usbmsc-lockmenu.png)。

1. RPC 写入 `/ext/usb_msc_marker.txt` = `RF-LAB-USB-MSC-MARKER-2026-12-20\n`,回读一致。
2. 桌面 `UP` 打开锁屏菜单 → `DOWN×3` 选中 `USB-Storage` → `OK`。RPC 会话立即断开
   (qFlipper bridge 主动关闭,预期行为)。
3. 设备日志:`qFlipperBridge RPC session closed` → `bridge-stopped free=94148` →
   `FuriHalUsbMsc MSC started: 31116288 sectors x 512 bytes`。
4. 主机侧:
   - `dmesg`:`usb-storage ... Flipper ESP32 SD-Card`, `[sdb] 31116288 512-byte logical blocks`,
     `sdb: sdb1`;
   - `lsblk`:`sdb 14.8G disk usb Flipper ESP32 SD-Card`,`└─sdb1 14.8G part`;
   - `mount -o ro /dev/sdb1 /tmp/usbmsc_mnt` 成功;`ls` 看到 Flipper SD 根目录结构;
   - 主机读取 `/tmp/usbmsc_mnt/usb_msc_marker.txt` = `RF-LAB-USB-MSC-MARKER-2026-12-20`
     (sha256 `aa3bda7d765fbfa428e977a2ddbdabdcd7a6f4af3a3bd81e1cacc2a951e7e13e`);
   - `umount` 成功。
5. USB-Storage 场景会停止 RPC bridge,主机无法再发返回键;脚本通过 CP2102 UART0 +
   esptool `default_reset/hard_reset` 复位退出场景;随后 RPC 重连 `ping` 通过,重新读取
   标记文件一致(SD 已重新挂载)。

## 2. BadUSB(自动运行 bench 参数 → HID 报告捕获)

原始记录:[`2026-12-20-flipper-badusb.log`](2026-12-20-flipper-badusb.log)、
HID 报告流 [`2026-12-20-flipper-badusb-hid.txt`](2026-12-20-flipper-badusb-hid.txt)。

实现说明:正常 BadUSB 流程需要进入脚本页后按物理 OK 才开始执行,而脚本一打开就会
通过 USB lease 抢占 qFlipper bridge,RPC 无法再发送 OK。为了无人工地验证主机侧,
在 `bad_usb_app.c` / `scene_work.c` 增加一个仅由启动参数触发的 bench 钩子:
`run:<path>` 等同于 `<path>` 并在进入脚本页后自动调用 `bad_usb_script_start_stop`;
菜单/普通文件参数行为不变。

1. RPC 写入 `/ext/rflab_badusb_test.txt`:
   ```text
   DELAY 6000
   STRING rflab
   ```
2. `app_start("bad_usb","run:/ext/rflab_badusb_test.txt")` 返回 0;日志:
   `BadUsbWorker Init` → `[BadUSB] auto-run requested by launch arg` →
   `FuriHalUsbComp Composite uninstalled` → `FuriHalUsbHid TinyUSB HID installed
   vid=046d pid=c529`。
3. 主机 `lsusb` 约 1 s 后出现 `046d:c529 Logitech Keyboard + Mice`;脚本用
   `sudo usbhid-dump -d 046d:c529 -e stream -t 12000`(先 detach 内核 HID 驱动,避免
   按键进入主机桌面)捕获中断 IN 报告(每行首字节 0x01 为 report ID):
   ```text
   01 00 00 15 00 00 00 00 00   # key 0x15 = r
   01 00 00 00 00 00 00 00 00   # release
   01 00 00 09 00 00 00 00 00   # key 0x09 = f
   01 00 00 00 00 00 00 00 00
   01 00 00 0F 00 00 00 00 00   # key 0x0F = l
   01 00 00 00 00 00 00 00 00
   01 00 00 04 00 00 00 00 00   # key 0x04 = a
   01 00 00 00 00 00 00 00 00
   01 00 00 05 00 00 00 00 00   # key 0x05 = b
   01 00 00 00 00 00 00 00 00
   ```
4. 脚本退出后通过 esptool 复位;RPC 重连 `ping` 通过,SD 上的脚本文件仍在。

## 3. U2F(枚举 + U2F HID INIT/PING)

原始记录:[`2026-12-20-flipper-u2f.txt`](2026-12-20-flipper-u2f.txt)、
[`2026-12-20-flipper-u2f.log`](2026-12-20-flipper-u2f.log)。

实现说明:`fam_config.py` 的 `_boards_with_u2f` 加入 `esp32div`(S3 的
`furi_hal_usb_u2f.c` 原本已编入);SD 上已有 `/ext/u2f/assets/cert.der` 与
`cert_key.u2f`。

1. `app_start("u2f")` 返回 0;日志 `U2fHidWorker` 启动、composite 卸载、
   `FuriHalU2F U2F HID installed (VID:PID 0483:5741)`。
2. 主机 `lsusb`: `0483:5741 STMicroelectronics Flipper Zero`, `iInterface 4 U2F`,
   HID report descriptor:`06 D0 F1 09 01 A1 01 09 20 ... 95 40 81 02 ... 95 40 91 02 C0`
   (FIDO Usage Page 0xF1D0,input/output 各 64 字节)。
3. 通过 `/dev/hidraw0` 发送 64 字节 U2F HID 帧(发现 `usbhid-dump` 重新绑定后需重新
   `chmod 666`):
   - **INIT**(CID `0xFFFFFFFF`,cmd `0x86`,len `0x0008`,nonce `01..08`):
     收到 64 B 响应,nonce 回显,内部分配 channel CID `0x1c944f96`,
     `protocol_ver=2`,`device_ver=1.0.1`,`caps=0x1`(wink);
   - **PING**(CID `0x1c944f96`,cmd `0x81`,len 5,payload `hello`):
     收到 `96 4f 94 1c 81 00 05 68 65 6c 6c 6f...`,CID/cmd/len/`hello` 完全回显。
4. 复位后 RPC 重连 `ping` 通过。

## 边界

- USB-Storage 只验证了主机**只读**挂载与读取;写入、并发访问、Windows/macOS 行为未验;
  设备端退出 USB-Storage 的物理 Back 键流程也未验(本轮用复位退出)。
- BadUSB 通过 `usbhid-dump` 捕获,未让按键进入真实桌面窗口;自定义 VID/PID/键盘布局、
  BLE HID 模式、鼠标/媒体键未验。`run:` 参数是 bench 钩子,不是 UI 流程改动。
- U2F 只验证 USB HID 枚举与不需要用户存在的 INIT/PING;REGISTER/AUTHENTICATE 需要
  主机客户端与物理确认,未验签名/证书链/浏览器兼容性。
- U2F 首次启动由设备自身改写了 SD 上 `cert_key.u2f`(日志 `Encrypting user cert key`),
  属于上游正常初始化行为;未测其他浏览器/系统驱动。
