# Windows 接手指南：GoPro HERO4 Black 原厂固件恢复

> **2026-12-11 结案更新：本恢复任务已全部完成并通过验收！**
> 已在实体 Windows 11（`PC13490F`，由 Mac 经 SSH 远程操作）打通 `4255:0009`（WinUSB + 主板后置原生口）与 `0525:a4a2`（微软 WHQL RNDIS），核验真实 512 MiB NAND 与在片 PTB，保存 17 MiB 只读校准区备份（`mtd1-calibration.bin`），经已审计 USB 以太网恢复环境刷回原厂 `HD4.02.03.00.00`（全 9 分区回读 SHA256 通过），验证拍照与机内删除正常，并经 **TF 卡成功升级回官方原厂 `v05.00.00`**。
> 完整实机复现步骤、脚本与六条避坑经验请直接阅读 [**`docs/USB_RECOVERY_GUIDE.md`**](USB_RECOVERY_GUIDE.md)。下文保留 2026-11-12 原始交接记录作历史档案。

更新日期：2026-11-12（Asia/Shanghai）。本文供未读过聊天记录的 AI 工具和操作人员独立接手。所有文件路径均相对项目根目录；迁移到 Windows 后自行确认实际根目录，不沿用 Mac 绝对路径。

## 1. 当前任务与最新授权

相机为 **GoPro HERO4 Black，HD4.02**。当前任务是恢复正常拍照、卡操作及固件更新能力，暂不推进 4K webcam 功能。

用户最新指令：

> 先打通 USB 通信，核对恢复镜像和擦写范围，然后直接恢复原厂固件，不再把完整备份作为前置条件。

用户接受固件降级。**完整 NAND 备份、查明当前所有补丁均不是恢复前置条件**；可做有助于核对擦写范围的最小读取，不应重新扩展成强制全量备份。镜像和范围核验完成后，在现有授权内推进恢复，不重复询问相同授权。

当前没有完成固件恢复，也没有可供回退的原机 NAND 备份。Windows 尚未做过实机验证，没有现成“已在本相机验证可用”的 Windows 刷机程序。

## 2. 接手者首先要知道的事实

| 项目 | 已知结果 |
|---|---|
| 普通启动 | 可启动；无卡提示“无 SD”；普通 USB 身份 `2672:000e` |
| SD 更新 | 原厂 v05.00.00 包逐文件校验、换卡、满电、清理 AppleDouble 后，仍开机立即提示更新失败 |
| 拍照 | 提示“SD 错误”，曾按键失灵，用户拔电池 |
| 机内删除全部 | 菜单返回正常界面，但回读 11 个既有文件 SHA256 未变，没有真正删除 |
| USB 底层入口 | 取电池、按住快门插 USB 后，枚举为 **`4255:0009`（Amba）**，480 Mbps |
| Mac 普通工具 | libusb 打开/复位失败，管理员权限未解决 |
| Mac 原生 IOKit | 标准设备描述符可读，配置描述符超时；底层寄存器 IN/OUT 超时 |
| 最新协议对照 | `SET_CONFIGURATION(0)` 成功，之后寄存器读取仍超时 |
| NAND | 未读回、未擦写；实际安装版本/补丁状态未知 |

已尝试直连、集线器、换 Mini-USB 线、重进底层模式、普通用户/管理员、原生接口、退出占用应用。不要在相同条件下无限重复。

ChatGPT 曾被记录为 USB 独占者，但不能认定它是全部失败的原因。没有独占标记的后续快照所对应测试也超时。迁移 Windows 是主机兼容性对照，并非已经证明相机硬件正常或 Windows 一定能解决。

## 3. 必须带到 Windows 的材料

**不要只克隆 Git 仓库。** `.gitignore` 忽略 `build/`、`firmware/`、`upstream/`、`.venv/`；本轮诊断源码、测试及交接文档已纳入本地提交；迁移前仍需检查 `git status` 是否有新的未提交内容。传输后检查下列实际文件是否存在。不要自动提交、推送或覆盖另一台电脑已有文件。

| 优先级 | 目录/文件 | 用途 |
|---|---|---|
| 必须 | 本文、`AGENTS.md`、`docs/`、`scripts/`、`diagnostics/`、`tests/`、`requirements.txt` | 最新授权、源码、工具、证据说明 |
| 必须 | `firmware/UPDATE.zip` | 用户下载的原厂 v05.00.00 更新包 |
| 必须 | `build/firmware-stock-restore-20261111/` | 原厂展开成员与 `patch-manifest.json` |
| 必须 | `build/recovery-audit/` | 上游固定版本源码、镜像、恢复包、提取脚本及 `audit-manifest.json` |
| 必须 | `build/usb-backup-bootstrap/` | 已修改的通用 libusb 装载源码、专用诊断镜像及清单；主机二进制是 Mac 版 |
| 必须 | `build/logs/` | SD 文件备份、USB 实测日志、占用快照；其中可能含用户原有媒体，保持本地保管 |
| 建议 | `build/usb-backup-native-20261112/` | Mac 原生变体及实验清单，供比较；不能直接用于 Windows |
| 后续开发需要 | `upstream/`、其他源码和构建产物 | 原项目参考资料；`upstream/` 只读 |
| 无需复用 | Mac `.venv/`、`build/python/`、Mac 主机可执行文件 | Windows 应新建环境，不能将 Mac 环境改名后运行 |

`build/recovery-audit/source.tar.gz` 是下载超时留下的不完整归档，**不得据此解包构建**。有效的单独源码在 `build/recovery-audit/source/`。

迁移只需复制文件，不需要格式化任何磁盘。历史 TF 卡盘号 `/dev/disk4s1` 不是 Windows 盘符，不得用于识别磁盘。

## 4. Windows 第一阶段：只建立并验证通信

### 4.1 识别设备和驱动

初次测试保持 TF 卡在电脑、相机无电池：拔 USB，按住顶部快门，插入数据线，松开，不按开机键。优先使用可确认的数据线和 USB 2.0 端口（如有），记录实际连接方式。

在设备管理器核对硬件 ID **`USB\VID_4255&PID_0009`**。不要对普通相机模式 `2672:000e`、集线器、键鼠或其他 USB 设备更换驱动。

可在项目根目录的 PowerShell 中保存枚举证据（不刷写）：

```powershell
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$logDir = Join-Path 'build/logs' ('windows-' + $stamp)
New-Item -ItemType Directory -Path $logDir -ErrorAction Stop | Out-Null
Get-PnpDevice -PresentOnly |
    Where-Object { $_.InstanceId -match '^USB\\VID_4255&PID_0009' } |
    Format-List Status, Class, FriendlyName, InstanceId |
    Out-File (Join-Path $logDir 'usb-device.txt') -Encoding utf8
```

安装驱动前记录原驱动名称/提供方/版本。若需要通用驱动，使用 [Zadig 官方站](https://zadig.akeo.ie/)并核对目标 ID。官方站列出 WinUSB、libusbK 等支持项；具体选择必须与所用工具/库兼容，不能随意更换其他设备驱动。

[上游作者的旧 HERO4 指南](https://www.tapatalk.com/groups/goprouser/how-to-reflash-firmware-onto-a-bricked-hero4-camer-t23149.html)记录过 Windows 使用 libusbK 的经验，但来自旧环境，**不是本机现代 Windows 已验证配置**。驱动、系统架构、工具位数和 USB 后端需要分别确认。

### 4.2 先做最小探针，别把枚举当作通信成功

在 Windows 新建 Python/编译环境。可参考 PyUSB/libusb，但不要照搬 macOS 的 IOKit 代码或 dylib 路径。

- `scripts/probe_usb_command_mode.py` 是 Mac 实验产物，含 `os.geteuid()`；不能原样承诺在 Windows 可运行。移植时记录平台与权限状态，不要用该调用检测 Windows 管理员权限。
- `diagnostics/usb-backup/probe_iokit.c`、`native_usb.c`、`native-init.patch` 是 macOS 专用；**不要应用 native-init.patch 来修改 Windows 初始化流程**。
- 通用装载基础在 `build/usb-backup-bootstrap/{gpboot.c,gp_api.c,gp_ddr.c,gp_lcd.c}`。该版本使用 libusb，保留上游复位/配置流程并加了传输失败即退出；Windows 需重新编译、核对依赖和日志。
- 默认上游 Windows EXE 不包含本项目的失败处理及 `--h4-backup` 限制，不能与自建工具混称。

最小验证顺序：记录枚举 → 打开目标设备 → 标准设备描述符 → 按审查过的协议检查底层读取。原 probe 的固定读取为 `bmRequestType=0xC0`、`bRequest=0`、`wValue=0x7017`、`wIndex=0x02B0`、长度 4，即 `0x701702B0` DDR 时钟配置寄存器；这不是 NAND 数据读取。该操作在 Mac 上失败，Windows 上仍需独立验证。

所有调用记录返回码、实际字节数与耗时。若需复位/配置，明确记录 USB 状态变化，不声称整段完全只读。若工具返回零字节或超时就停止，不把全零数据当有效读数，不立即接着刷写。

## 5. 两类镜像必须分清

### A. 原厂 v05.00.00 SD 更新包

`firmware/UPDATE.zip` 与 `build/firmware-stock-restore-20261111/UPDATE/` 已在 Mac 核验，但本相机拒绝 SD 更新。它是更新容器，**不能直接当作 NAND 原始镜像写到 `/dev/mtd0`**。

迁移后可用 PowerShell 对清单中的成员逐项复核（只读）：

```powershell
$base = 'build/firmware-stock-restore-20261111'
$manifest = Get-Content (Join-Path $base 'patch-manifest.json') -Raw | ConvertFrom-Json
foreach ($member in $manifest.members.PSObject.Properties) {
    $file = Join-Path (Join-Path $base 'UPDATE') $member.Name
    $actual = (Get-FileHash -LiteralPath $file -Algorithm SHA256 -ErrorAction Stop).Hash.ToLowerInvariant()
    if ($actual -ne $member.Value) { throw "SHA256 mismatch: $($member.Name)" }
}
$zipHash = (Get-FileHash -LiteralPath 'firmware/UPDATE.zip' -Algorithm SHA256 -ErrorAction Stop).Hash.ToLowerInvariant()
if ($zipHash -ne $manifest.zip_sha256) { throw 'UPDATE.zip SHA256 mismatch' }
'Stock package hashes matched'
```

### B. 上游 USB 恢复包（v3.00）

上游固定提交：`evilwombat/gopro-usb-tools@d1aa2bdf33710c79613a8cc461deebd88bac7ef9`。有效材料在 `build/recovery-audit/`，关键哈希及归档成员长度见 `audit-manifest.json`。它的 “Offline audit only” 标记表示当时尚未核验为可执行恢复方案，不能删除标记就视为通过核验。

已审查的默认流程：`--h4-recovery` 传入 `autoreflash` → 临时 Linux 从 TF 卡读取 `h4-recovery.tgz` → 约 5 秒倒计时 → 擦除固件区并写多个部分。还会启动 telnet root shell、写卡文件；缺少逐步骤错误检查和写后验证，最后无条件显示完成。

本轮相机 SD 路径也存在故障，所以 **USB 临时环境启动成功不等于它能读恢复卡**。必须单独验证恢复环境能读取并核验所需包；若仍不能读卡，应重新设计已审查的传输途径，不跳过镜像验证。

禁止把初始探针阶段变成双击 `h4_recover_win.bat`。取消完整备份要求，不代表默认脚本已满足镜像和范围核验。

### C. 项目专用诊断/备份 initrd

`build/usb-backup-bootstrap/initrd-h4s.lzma` 是去掉自动刷写和 root shell 的专用镜像，与 `build/recovery-audit/initrd-h4s.lzma` **同名但内容、用途不同**。不可混放或替换。

`gpboot-backup` 只接受 `--h4-backup`，不含恢复功能。专用只读服务可辅助取得分区/坏块等信息；不必执行完整备份。若它在 Windows 成功启动，可识别新出现的相机网卡后仅为该网卡配置 `10.9.9.2/24`，服务为 `10.9.9.1:2324`；不要改默认路由或其他网卡。`scripts/fetch_nand_backup.py --metadata-only <新目录>` 的参数也可按该脚本帮助调整使用。网络枚举与驱动在 Windows 未验证。

## 6. 擦写范围核验表：来自脚本，不是实机布局

以下仅转录 `build/recovery-audit/payload-scripts/recovery.sh` 的预期写入偏移，用于审核，**不是可直接执行的刷写指令**：

| 部分 | 上游文件 | 相对 `/dev/mtd0` 的起始偏移 |
|---|---|---|
| BST | `loaders/section_0` | `0x00000000` |
| PTB | `ptb-h4-v3.00.bin` | `0x00020000` |
| BLD | `loaders/section_1` | `0x00060000` |
| PBA | `loaders/section_2` | `0x000A0000` |
| RTOS | `firmware/section_1` | `0x040A0000` |
| DSP | `firmware/section_0` | `0x080A0000` |
| ROMFS | `firmware/section_2` | `0x0A0A0000` |
| Linux | `firmware/section_3` | `0x0C0A0000` |
| RootFS | `firmware/section_4` | `0x0D0A0000` |

默认内核命令行将 NAND 前 **507008 KiB** 划为 `firmware_raw`，其余为只读 `calibration_data`；脚本会先擦整个 `/dev/mtd0`，不只是覆盖上述文件长度。实际芯片容量、分区、坏块及校准范围尚未读回确认。

写入前需要把每个文件的 SHA256、字节数、起止范围、擦除覆盖范围以及坏块跳过行为列清楚。不能仅因为 `/proc/mtd` 名称吻合或内核参数写了 “ro”，就假定校准数据边界正确。按需读取几何/分区/坏块等最小信息即可，不要求整片备份。

将失败即停、每步日志和必要写后核验落实到实际恢复代码中。上游 BusyBox `nandwrite` 行为的审查材料在 `build/recovery-audit/busybox-1.23.2-nandwrite.c`；不能凭其他版本工具的选项含义推断当前行为。

## 7. 已有证据索引与容易误判的地方

- 综合记录：`docs/RECOVERY_SESSION_20261111_20261112.md`；逐轮过程：`docs/RECOVERY_AUDIT_20261111.md`。
- 原厂失败：`build/logs/card-after-stock-failure-20261111/`。
- 卡文件备份：`build/logs/sd-photo-error-20261111T134815Z/files/`；这是卡文件，不是 NAND 备份。
- 删除未生效：`build/logs/camera-format-comparison-20261111T150327Z.json`。
- Mac 管理员失败：`build/logs/usb-open-probe-20261111T230340216961Z.log`。
- 原生装载器首条写超时：`build/logs/usb-backup-native-20261111T230702Z.log`。该请求写 DDR 配置寄存器 `0x701702B0`，不能保证超时请求完全未生效，但没有进入 NAND 操作。
- 新线读超时：`build/logs/usb-new-cable-probe-20261112T002104Z.log`。
- 显式 USB 配置零成功后仍超时：`build/logs/usb-config-zero-20261112T002650Z.log`。

旧版原生探针曾在第二次请求失败后返回进程退出码 0，v2/v3 已修复。判断历史结果必须看 `secondary_request` 和字节数，不只看退出码。

当前内部可能有 SD 禁写补丁，只是待证实假设。五个候选函数地址在 `scripts/patch_firmware.py`；未查明它们不再阻止直接恢复，恢复前仍不能把 RTOS 虚拟地址当作 NAND 偏移。

## 8. Windows 接手后的执行与交付顺序

1. 确认材料齐全、最新授权、Windows 版本/架构、设备 ID、驱动及 USB 拓扑；在新目录保存日志。
2. 建立 Windows 原生通信探针或审查后的装载工具，取得成功的底层命令返回。失败先定位驱动/工具/端口，不启动自动刷写。
3. 核验来源、机型、实际恢复版本、逐文件哈希和擦写范围。必要时通过临时 RAM 环境取得最小布局信息。
4. 整理具体可执行恢复步骤，记录擦除对象、校准保护范围、错误处理及写后验证。按用户现有授权直接恢复原厂，不等待完整 NAND 备份。
5. 依据选用恢复方案的启动步骤重启，记录版本；验证单张照片可保存且能在电脑读取、机内删除确实生效、官方更新可以进行。
6. 恢复通道正常后再回到 webcam/4K 项目，不立即叠加自定义补丁。把 Windows 的实测结果更新进项目，注明日志和构建来源。

向用户汇报应说明完成到哪一阶段、刷入的确切版本、核验结果及遗留问题。当前这份交接文件没有执行任何 Windows 操作或相机擦写。

## 9. 必须继承的项目规则和冲突说明

- 遵守 `AGENTS.md`：`upstream/` 只读、日志只增不删、既有 `build/card-*` 不覆盖。Windows 新盘符必须重新确认。
- 4K 禁止写 SD；此轮恢复原厂后测试普通拍照属于恢复验收，不是在实现 4K 落卡兜底。
- 相机 shell 很旧，不依赖 `mktemp`、`timeout`、算术扩展；不以 uptime/PID 判定重启；不在挂载瞬间调用 CSI `0x43`。
- 旧文档“先完整备份才能恢复”已被用户最新指令取消；保持历史证据但不沿用该门槛。
- 旧文档“不改 loader/kernel/DSP”是原补丁范围；本轮用户已授权核对范围后恢复原厂并接受降级。
- Mac 本地 Python 3.10.22 / libusb-package 1.0.30.1 与旧文档 3.10.11 / requirements 中 1.0.30.0 不同。Windows 重建环境后记录真实版本，不宣称原样复现。
- Mac 原生路径跳过复位，与通用 libusb 路径不同；Windows 不应无依据复制这个实验性变更。
- 完整 webcam 模块构建校验本轮未执行；四项备份服务模拟测试不等于 Windows 或相机验证通过。

## 10. 核对过的上游来源

- [固定提交的 gopro-usb-tools](https://github.com/evilwombat/gopro-usb-tools/tree/d1aa2bdf33710c79613a8cc461deebd88bac7ef9)。重新取得源码时固定提交，避免无记录地换成最新版。
- [HERO4 USB 恢复作者说明](https://www.tapatalk.com/groups/goprouser/how-to-reflash-firmware-onto-a-bricked-hero4-camer-t23149.html)。其 Windows 驱动经验和恢复说明需结合源码审核；不是本项目成功案例。
- [Zadig 官方下载与说明](https://zadig.akeo.ie/)。驱动安装应针对已核对的单个设备。

交接时可以直接对新 AI 说：**“先读 `docs/WINDOWS_RECOVERY_HANDOFF.md`，按最新授权继续 Windows USB 通信排查和原厂恢复；完整备份不是前置条件。不要重做已经无效的 Mac 实验，也不要未经镜像与范围核验就运行自动恢复脚本。”**
