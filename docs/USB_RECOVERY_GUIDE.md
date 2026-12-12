# GoPro HERO4 Black（HD4.02）USB 底层救砖与原厂恢复实战手册

> **实机验证日期**：2026-12-11（Asia/Shanghai）
> **验证机型**：GoPro HERO4 Black（HD4.02，序列号 `C3121125406903`，Micron 512 MiB NAND）
> **最终结果**：✅ 已从“TF 卡无法升级、拍照报 SD 错误、机内删除失效”的锁死状态，完全经 **USB 线（不依赖 TF 卡）** 刷回干净原厂 `HD4.02.03.00.00`（全 9 分区写后 `nanddump` 回读 SHA256 校验通过），随后实测拍照、机内删除恢复正常，并经 **TF 卡官方升级通道** 顺利升回原厂 `HD4.02.05.00.00`。
>
> **长期价值**：后续做统一双模式固件或任何新固件实验时，即便再次把 RTOS 写卡路径或 TF 卡更新入口锁死，也可按本手册在 **约 3–5 分钟内安全救回原厂**，且完整保护机身唯一校准区（`calibration_data`）。（注：导致此次锁死的旧版 `--no-sd-write`/`--webcam-4k` 开关已于 2026-12-12 查明根因并废除，详见 [`TF_UPDATE_FAILURE_ROOT_CAUSE.md`](TF_UPDATE_FAILURE_ROOT_CAUSE.md)。）

---

## 1. 适用症状与背景

当 HERO4 Black 出现以下症状时，继续格式化 TF 卡、换卡、充电、清 `._*` 均无效，应直接走本手册的 USB 底层恢复路径：

1. 放入已逐文件校验 SHA256 的官网原厂 `UPDATE/`，开机**立刻提示「摄像机更新失败」**，不进入双箭头闪烁流程；
2. 正常开机后拍照提示 **「SD 错误」**（甚至按键卡死需拔电池）；
3. 机内执行「设置 → 删除 → 全部」返回正常界面，但卡上原有文件实际一个都未删除；
4. 诊断卡写入脚本也无法生成 `h4-diag.log`。

### 2026-12-11 实机查明的在片真相

经只读 RAM Linux 直接读取机身 NAND 与在片分区表（PTB，`0x20000`），证实：

- **NAND 硬件完好**：Micron 512 MiB（`0x20000000`），擦除块 `128 KiB`（`0x20000`），页 `2048 B`，OOB `64 B`，6-bit ECC `corrected=0 / failed=0`。全片仅末尾 4 块（`0x1ff80000`–`0x1ffe0000`，BBT 区）标记为坏块，**固件区 `0x00000000`–`0x1ef1ffff` 零坏块**。
- **在片 PTB 实证**：`BST`、`BLD`、`PBA`、`DSP`、`ROM`、`LNX` 六个分区 CRC 均与官网原厂 v05.00.00 逐字节一致，**仅 `PRI`（RTOS，`0xf9b24f44`）与 `RFS`（RootFS，`0xea1f7e7e`）为补丁修改版**。
- **校准区边界实证**：在片 `flpart_meta_t` 明确显示 `Calibration Data` 位于块 `3961`–`4093`（`0x1ef20000`–`0x1ffc0000`，共 `17,024 KiB`），其后 2 块（`0x1ffc0000`–`0x1fffe000`）为 on-flash BBT。这与内核参数 `mtdparts=ambarella_nand:507008k(firmware_raw),-(calibration_data)ro`（`mtd0 = 0x1ef20000`，`mtd1 = 0x010e0000`）**逐块精确吻合**。

---

## 2. 端到端恢复架构（不依赖 TF 卡）

```mermaid
flowchart TD
    A["1. 拔电池+不插TF卡<br/>按住顶部快门插主板后置USB"] --> B["枚举 Amba 4255:0009<br/>绑定系统自带 WinUSB"]
    B --> C["2. gpboot_h4_windows.py<br/>初始化 DDR + 1000字读写自检"]
    C --> D["3. 装载 evilcortex + zImage +<br/>已审计恢复 initrd 到 RAM"]
    D --> E["4. Cortex-A9 启动<br/>枚举 0525:a4a2 并绑定微软 RNDIS"]
    E --> F["5. 仅为相机网卡配 10.9.9.2/24<br/>先核对 /proc/mtd 与 ro 保护"]
    F --> G["6. 端口 2327 备份只读 mtd1<br/>calibration_data (17 MiB)"]
    G --> H["7. 端口 2326 上传 h4-recovery.tgz<br/>相机端验包与全9分区 SHA256"]
    H --> I["8. 仅擦写 /dev/mtd0<br/>全9分区写入 + nanddump 回读 SHA256"]
    I --> J["9. 拔线静置10s -> 装电池开机<br/>验拍照/删除 + TF卡升回 v05.00.00"]
```

### 为什么不直接运行上游 `gopro-usb-tools` 的 `h4_recover_win.bat` / `autoreflash.sh`？

| 风险项 | 上游默认 `autoreflash.sh` | 本仓库已审计 USB 以太网恢复流程 |
|---|---|---|
| 镜像来源 | 从 **TF 卡** 读取 `h4-recovery.tgz` 并写卡（本机 SD 路径已异常，极易失败） | **完全绕开 TF 卡**，经 `10.9.9.1` USB 以太网传进 256 MiB RAM `tmpfs` |
| 安全边界 | 启动 telnet root shell、ftpd、udhcpd、自动执行 `/card/init.sh` | 剔除 `telnetd`/`ftpd`/`udhcpd`/`autoreflash.sh`，仅内置极简定点静态工具 `netpipe` |
| 刷前校验 | 不校验压缩包或 9 个分区成员哈希 | 擦除前校验 `/proc/mtd`、内核 `ro` 标志、压缩包及 **全 9 分区 SHA256**，任一不符立即中止 |
| 校准区保护 | 依赖命令行参数，无留底 | 内核强制 `mtd1` 只读（`mtd1_flags=0x0`）+ 擦前 4 秒自动拉取 17 MiB `mtd1-calibration.bin` 留底 |
| 刷写与回读 | `flash_eraseall` / `nandwrite` 重定向到 `/dev/null` 且不检查退出码，无写后验证 | 每步 fail-fast 检查退出码；写完后**全 9 分区逐一 `nanddump --bb=skipbad` 按页对齐回读并核对 SHA256** |

---

## 3. 最宝贵的六条实战避坑经验（全部实测验证）

### 经验 1：不要死磕 macOS Apple Silicon，直接用实体 Windows / Linux 主机
- **实测对比**：在 Mac Studio（Apple Silicon）上，同一台相机、多根线、直连/Hub、普通用户/root、`libusb`/原生 IOKit、`SET_CONFIGURATION(0)` 全都试过，只能读 18 字节标准设备描述符，配置描述符与所有 vendor 控制传输（含读取 `0x701702B0`）一律 `0xe0004051` 超时。
- 换成同一局域网的实体 Windows 11 主机（`PC13490F`，可从 Mac 直接 SSH 远程控制）后，**`0.0 ms` 一次读通** `0x701702B0 = 0x29200008`。

### 经验 2：Windows 11 开启 HVCI（内存完整性）时，用系统自带 `WinUSB`，不要强装旧版 `libusbK.sys`
- 旧论坛指南普遍写着让 Zadig 给 `4255:0009` 装 `libusbK`。但在现代 Windows 11（实测 `SecureBoot = True`、`Win32_DeviceGuard SecurityServicesRunning = {2}` 即 HVCI 开启）环境下，2014 签名的 `libusbK.sys` 存在内核签名/HVCI 兼容性隐患。
- **已验证解法**：写一个 25 行的最小 INF，仅匹配 `USB\VID_4255&PID_0009`，通过 `Include = winusb.inf` / `Needs = WINUSB.NT` 直接复用 Windows 11 系统自带的 `winusb.sys`（零第三方内核驱动！），用官方 `libusbK` 包里的 `dpscat.exe` 生成本地签名 `.cat`，再以管理员执行 `pnputil /add-driver ... /install`。
- **实测效果**：无需图形界面（纯 SSH 即可完成），不干扰普通相机 `2672:000e` 或任何其他 USB 设备，`pyusb` + `libusb-package` 直接通过 `ctypes` 调 `libusb_control_transfer` 达到 **14,184 次/秒**，无需 `libusb_reset_device` 或 `SET_CONFIGURATION(0)`。

### 经验 3：无电池进底层模式时，必须插主板后置原生 USB 口，避开机箱前置内部 Hub（最隐蔽的坑）
- **实测事故**：首次在 Windows 上插机箱前置 USB 口（拓扑位于内部 `ASMedia ASM1074` Hub `USB\VID_174C&PID_2074` 下），只读探针和 91 条 DDR 初始化全部成功，但连续写 DDR 到第 744 个字（`0xc0000b9c`）时突然返回 `-7`（超时），随后整机 USB 挂死直到拔线复位。
- **实测根因与解决**：无电池时相机全靠 USB VBUS 供电，DDR 拉起高速写入瞬间电流上升，机箱前置长线 + 内部 Hub 容易掉压或丢包。**换插主板后置原生 USB 口（直连 `USB\ROOT_HUB30`）后**，同一条线立刻以 **10,695–14,184 xfers/s** 零错误通过 1000 字 DDR 读写回读自检，并一次完成 2.1 MiB 内核 + initrd 装载。

### 经验 4：RAM Linux 启动后 `0525:a4a2` 会被 Win10/11 误绑成串口（`usbser.sys`）
- **现象**：Cortex-A9 启动后，相机从 `4255:0009` 消失并重新枚举为 `USB\VID_0525&PID_A4A2`（兼容 ID 含 `USB\Class_02&SubClass_02&Prot_FF`，标准 Linux `g_ether` RNDIS 网卡）。但 Windows 10/11 默认会用 `usbser.inf` 把它错认成 `Ports` 类的“USB 串行设备（COM 口）”，导致根本没有网卡出现。
- **已验证解法**：使用精确硬件 ID 匹配 `USB\VID_0525&PID_A4A2` 且引用系统自带 `netrndis.inf` 的签名 RNDIS 驱动（本次使用本机已有的微软 WHQL 签名 `RNDIS.inf`，`pnputil /add-driver RNDIS.inf /install` 一次接管，立即出现 `USB Ethernet/RNDIS Gadget`）。
- **配 IP 要点**：仅为该 RNDIS 网卡配置 `10.9.9.2/24`（**不设默认网关**，不碰宿主主网卡与路由），并且要等 IPv4 地址状态进入 `Preferred`（约 2–3 秒 DAD 完成后 `ping 10.9.9.1` 才 `0 ms` 通，立刻连会短暂 `WinError 10060`）。

### 经验 5：无电池运行 RAM Linux 存在约 9 分钟自动断电窗口
- **实测观察**：只读探查轮次中，相机于 `22:43:57` 启动 RAM Linux，在 `22:52:47`（约 8 分 50 秒后）突然断开 USB 断电（疑似 AS3715 PMIC 无电池运行超时/供电保护）。
- **对策**：恢复流程不要手工分步慢吞吞操作，必须用编排脚本（`scripts/win_run_recovery.ps1`）在引导完成后立刻自动配 IP、拉校准区、传包、擦写、回读校验。实测整个端到端流程仅耗时 **2 分 37 秒**（其中内核+initrd 装载 43 秒，进 Linux 到全 9 分区校验完毕仅约 80 秒），留有极充足的安全余量。

### 经验 6：写后回读校验要注意 `nandwrite -p` 的 2048 字节页填充
- 上游 BusyBox 1.23.2 的 `nandwrite -p` 在写入非 2048 字节整数倍的分区（`BLD` `62508` B、`PBA` `1087552` B、`RTOS` `13109360` B、`Linux` `5068472` B）时，会把最后一页剩余字节**补零（`0x00`）** 到 2048 字节对齐。
- `nanddump --bb=skipbad -s OFFSET -l PADLEN` 按 2048 字节页整页输出，因此写后回读校验比对的是**源文件按 2048 字节补零后的 SHA256**（不是未补零的原始长度 SHA256），这样可在不依赖 `head -c` 的极简 BusyBox 下做到逐页 100% 密码学校验。

---

## 4. 完整复现步骤（供日后再次救砖直接照做）

### 前置材料（离线固定，不随 Git 分发）
- `firmware/UPDATE.zip` 与 `build/firmware-stock-restore-20261111/UPDATE/`（官网原厂 `v05.00.00`）
- `build/recovery-audit/h4-recovery.tgz`（SHA256 `c92c3c58049abdea33d087d95c0fd396c031ca658a586a02f0b502b6918952a1`）
- `build/usb-backup-bootstrap/` 中的 `zImage-h4-recovery`（`a2e95a44…`）与 `evilcortex/evilcortex`（`4c599ed9…`）
- `build/win-recovery-bootstrap/initrd-h4-recovery-audited.lzma`（由本仓库脚本重建，见下）

### 步骤 A（开发机 Mac，重建已审计恢复 initrd，只需做一次）

```sh
# 编译静态 ARM netpipe（Zig 0.13.0）、语法检查 init、打包已审计恢复 initrd
.venv/bin/python scripts/pack_audited_recovery_initrd.py
```

产出 `build/win-recovery-bootstrap/initrd-h4-recovery-audited.lzma`（SHA256 `9d3695ff319482dafad67ffe6cad1d137cc70385465440ae80b1a88a75c67c3c`）与 `recovery-bootstrap-manifest.json`。

### 步骤 B（Windows 主机一次性环境准备，管理员 PowerShell）

1. 将仓库与 `build/{firmware-stock-restore-20261111,recovery-audit,usb-backup-bootstrap,win-recovery-bootstrap}` 及 `firmware/UPDATE.zip` 复制到 Windows 根目录。
2. 建独立 Python 虚拟环境（如需经代理访问外网可按需加 `--proxy <代理地址>`）：
   ```powershell
   python -m venv .venv-win
   .\.venv-win\Scripts\pip.exe install pyusb libusb-package
   ```
3. **一次性驱动绑定**（仅绑定两个特定 VID/PID，绝不动 `2672:000e`）：
   - `USB\VID_4255&PID_0009` → 绑定系统自带 `winusb.inf`（`oem103.inf`）。
   - `USB\VID_0525&PID_A4A2` → 绑定引用 `netrndis.inf` 的签名 RNDIS 驱动（`oem104.inf`）。

### 步骤 C（相机进入底层模式 & 验证最小探针）

1. 相机**拔线、取电池、不插 TF 卡**，静置 5 秒。
2. **按住顶部快门键不松手** → 插入 Windows **主板后置原生 USB 口** → 1–2 秒后松开快门键，**不要按开机键**。
3. 先跑只读最小探针确认通信通畅（预期 `0.0 ms` 返回 `REG_0x701702B0=0x29200008` 与 `PROBE_PASS`）：
   ```powershell
   .\.venv-win\Scripts\python.exe scripts\probe_usb_windows.py
   ```
   （可选：如首次换新机器/新线，先跑 `scripts\gpboot_h4_windows.py --ddr-test-only` 确认 1000 字 DDR 读写回读全过，然后再断电重进底层模式。）

### 步骤 D（可选：只读核验在片 NAND 与 PTB）

如需先只读确认芯片几何/坏块/PTB，可引导只读环境：
```powershell
.\.venv-win\Scripts\python.exe scripts\gpboot_h4_windows.py --h4-backup
# 等 RNDIS 上线并配 10.9.9.2/24 后：
.\.venv-win\Scripts\python.exe scripts\fetch_nand_backup.py --metadata-only build\logs\nand-metadata-new
```

### 步骤 E（一键执行已审计原厂 `v03.00.00` 恢复）

在相机刚重新进入 `4255:0009` 后直接运行（全程约 2.5–3 分钟，期间**勿碰线**）：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\win_run_recovery.ps1
```

脚本按顺序自动执行：
1. 核对 `zImage-h4-recovery`、`evilcortex`、`initrd-h4-recovery-audited.lzma` SHA256 → DDR 初始化与 1000 字自检 → 装入 RAM 并拉起 Cortex-A9；
2. 等待 `USB Ethernet/RNDIS Gadget` 上线，自动配 `10.9.9.2/24`（无网关）并等待 `10.9.9.1` 可达；
3. 核对 `/proc/mtd` 与 `mtd1_flags=0x0`（只读校准区）→ 从端口 `2327` 下载 17,694,720 B `mtd1-calibration.bin` 留底；
4. 核对本地 `h4-recovery.tgz` SHA256 → 经端口 `2326` 上传到相机 RAM → 相机端二次验包与全 9 分区 SHA256；
5. 仅擦除 `/dev/mtd0` → 逐分区写入并逐分区 `nanddump` 回读核对 SHA256 → 输出 `R99 RECOVERY_COMPLETE_ALL_9_VERIFIED` 与 `=== ALL_RECOVERY_PHASES_SUCCEEDED ===`。

### 步骤 F（断电重启、验拍照/删除、经 TF 卡升回 `v05.00.00`）

1. 拔掉 USB 线，**静置 10 秒**；装入充满电的电池，**再静置 10 秒**；按开机键正常开机（确认进入 `HD4.02.03.00.00`）。
2. 插入 TF 卡，拍 1–3 张照片，电脑确认照片 JPEG 有效且 EXIF 为 `HD4.02.03.00.00` + 原机序列号；再在相机菜单执行「设置 → 删除 → 全部」，电脑确认 `DCIM/` 真正被清空。
3. 把 TF 卡插进读卡器，写入已核验的官网原厂 `v05.00.00` `UPDATE/`（3 个文件逐一复核 SHA256，Mac 上需 `dot_clean -m /Volumes/<VOL>/UPDATE`），安全弹出。
4. 关机插卡、正常开机 → 进入官方双箭头闪烁升级（约 2 分钟，期间可能重启 1–2 次）→ 升级完成后确认版本回到 **`v05.00`**（`HD4.02.05.00.00`）。

---

## 5. 2026-12-11 实机恢复完整证据索引

### 5.1 关键归档目录
- 只读 NAND 元数据与原在片 PTB：[build/logs/nand-metadata-20261211-225146/](../build/logs/nand-metadata-20261211-225146/)（`info.txt`、`mtd.txt`、`boot.txt`、`map.txt`、`data-000.bin`、`data-123.bin`）
- 正式恢复全过程日志与校准区备份：[build/logs/windows-recovery-20261211T150552Z/](../build/logs/windows-recovery-20261211T150552Z/)
  - [camera-recovery.log](../build/logs/windows-recovery-20261211T150552Z/camera-recovery.log)：相机端完整 61 行擦写与回读日志
  - [recovery-summary.json](../build/logs/windows-recovery-20261211T150552Z/recovery-summary.json)：恢复摘要
  - `mtd1-calibration.bin`：`17,694,720` B，SHA256 `e77978bbddc7d54b775907935a166eb183851538830fdae32e6a08f58942bc3a`
  - `windows-usb-probe-*.log`、`windows-ddr-test-*.log`、`windows-boot-readonly-*.log`、`windows-recovery-boot-*.log`

### 5.2 全 9 分区写入与写后 `nanddump` 回读核验表

| 分区 | 镜像成员 | `/dev/mtd0` 偏移 | 原始长度 (B) | 页对齐长度 (B) | 写后回读 SHA256（实测 9/9 匹配） |
|---|---|---|---|---|---|
| BST | `loaders/section_0` | `0x00000000` | `2,048` | `2,048` | `290a987bc5444e0d0494c659024218629cd0f78692a46c662b2a54329123135e` |
| PTB | `ptb-h4-v3.00.bin` | `0x00020000` | `262,144` | `262,144` | `540722ee0ac66ee8f6214eaceef484fea46da119f5eb35cca0b9e3658818ac1e` |
| BLD | `loaders/section_1` | `0x00060000` | `62,508` | `63,488` | `f30c9c6985d63da1319c46f878ca1f6b339acb640ea4c9a2f14357ba37c93cf9` |
| PBA | `loaders/section_2` | `0x000a0000` | `1,087,552` | `1,089,536` | `98c0c4384cc4adf9dba9c7561d781f0df177c98ec68fdd66d539e6ac0f611bca` |
| RTOS | `firmware/section_1` | `0x040a0000` | `13,109,360` | `13,111,296` | `88130a29c16d2d666068e877da8103927742dd75a682eb47d676ca1698a47d72` |
| DSP | `firmware/section_0` | `0x080a0000` | `7,870,464` | `7,870,464` | `a243b6c0670e578543733c7d2f1d790b26ebb2c80066273bebcf832ffe221c75` |
| ROMFS | `firmware/section_2` | `0x0a0a0000` | `11,339,776` | `11,339,776` | `12a69e3effe2e7f33d89a24be06e443c844c43d29fca6ff3fbe604fec31e83a1` |
| Linux | `firmware/section_3` | `0x0c0a0000` | `5,068,472` | `5,068,800` | `cfed6dd894384200922fa4d08b0069dd93fb8767ebf0192205648f6bce26fec1` |
| RootFS | `firmware/section_4` | `0x0d0a0000` | `26,607,616` | `26,607,616` | `1994ada4386c92ea85df40670ab15db8c0a1b2e3a1e8f68067a5c9db09ad7806` |

### 5.3 恢复后三项实机验收结果

| 验收项 | 实机证据 | 结果 |
|---|---|---|
| 拍照落盘 + 校准/身份保留 | Windows MTP（`2672:000e`）读出 `GOPR0001–0003.JPG`（3.61 MB / 2.98 MB / 3.19 MB），JPEG SOI/EOI 完好，EXIF 含 `HERO4 Black`、`HD4.02.03.00.00`；`MISC/version.txt` 确认原机序列号 `C3121125406903` 与原机 Wi-Fi MAC `d4d9198e7576` 完整保留 | ✅ 通过 |
| 机内“删除全部” | 执行后经 MTP 与读卡器（`F:\`）双确认 `DCIM/` 完全清空 | ✅ 通过 |
| TF 卡官方固件升级 | 写入官网原厂 `v05.00.00` `UPDATE/`（3/3 文件 SHA256 在卡复核通过），装卡开机正常进入升级流程并成功升回 **`v05.00`** | ✅ 通过 |
