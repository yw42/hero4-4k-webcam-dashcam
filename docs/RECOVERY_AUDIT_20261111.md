# 2026-11-11 更新失败复测与 USB 恢复审查

> 本文件按过程保留证据，早期“下一步”和连接状态可能已被后续试验取代。当前结论、纠正事项和接手顺序请先读 [整理后的聊天交接记录](RECOVERY_SESSION_20261111_20261112.md)。

> **2026-11-12 授权更新：** 用户明确取消完整 NAND 备份前置条件，改为先打通 USB 通信、核对恢复镜像和擦写范围，然后直接恢复原厂固件，接受降级。下文“先备份再恢复”保留为历史，不能继续作为当前门槛。本次仅更新方案，未执行擦写。

## 实机证据

- 用户确认使用另一张 64GB 卡、电池充满。主机读取容量约 62.5 GB，FAT32 + MBR，`diskutil verifyVolume` 返回 0；没有执行格式化。
- 官网下载 `firmware/UPDATE.zip` 与既有原厂成员清单一致；复制到卡后逐文件 SHA256 与本轮 `patch-manifest.json` 一致。
- 清理 UPDATE 内 AppleDouble 后仍立即失败。随后清除卡根 `._UPDATE`，再次检查目录与三个成员哈希、安全弹出后，用户报告仍立即失败。
- 失败后卡上未找到错误日志；三个固件成员没有变化。只读检查与相关文件备份在 `build/logs/card-after-stock-failure-20261111/`。
- 不插卡可以启动并提示“无 SD”；USB 枚举为 GoPro `2672:000e`，480 Mbps。不能据此认定运行的是未修改的原厂固件。
- 最初 USB 底层模式尝试未取出电池，不能作为失败证据。更正操作后主机实际观察到 Amba `4255:0009`，480 Mbps，见 `build/logs/usb-battery-recheck-20261111T125509Z.json`。
- 用户确认直连 Mac 后置 Type-A 接口。IOUSB 中的 Hub 层级不足以判断外接扩展坞。

现有证据支持进一步调查相机端更新条件，不证明补丁因果关系、NAND 损坏或恢复一定可行。

### 正常启动诊断卡的后续结果

独立元数据诊断卡 v1、增加入口记录的 v2 均未在卡上生成日志；两次回读脚本及 `hero4-mode` 哈希一致。v2 在模式/锁检查之前写 `S00`，所以旧模式锁不能单独解释完全无日志；但 `S00` 之前仍有卡路径解析、4K 禁写标记检查和文件写入，不能据此断定 mount 钩子不存在或固件已变成原厂。用户报告 v1 屏幕无异常；v2 按完全断电测试流程返回卡，实际断电细节未独立观察。

这些测试没有获得 `/proc/mtd`、ECC 计数或 NAND 备份。当前应先验证相机能否识别此卡并保存一张照片，区分卡访问问题与脚本入口/保护条件问题。主机可正常读写 FAT32 不证明相机侧可以读写；普通无卡 USB 枚举也不证明当前补丁状态。

### 拍照测试：SD 错误并失去按键响应

用户随后报告按快门即提示“SD 错误”，按键失灵，不能正常关机，最终取出电池。卡回读没有新照片，也没有诊断日志。已备份全部可遍历文件（12 个、131398382 字节）并逐文件复核备份哈希，证据在 `build/logs/sd-photo-error-20261111T134815Z/`。备份包含原有录像及诊断/已禁用的更新文件，无读取错误。

此次电脑端 `diskutil verifyVolume` 未执行：自动审批服务因使用额度限制无法完成审核；不是工具返回文件系统损坏，也不是安全拒绝。此前成功的文件系统检查不能代替本次检查。

结论更新：故障涉及普通拍照/卡访问，不再能按“只有固件更新入口失败”处理。卡格式/兼容性、卡槽或相机 SD 控制路径、当前固件写卡限制仍未区分。GoPro HERO4 Black 原厂手册对 SD ERR 建议在相机内重新格式化；下一步在备份后做机内格式化及单张照片测试，不执行全量 NAND 恢复。机内格式化将清除卡上的诊断脚本和旧媒体，成功与否均需用户报告，不能预先认定会解决问题。

### 机内“删除 → 全部”返回后，旧文件实际上全部保留

用户确认菜单操作自行返回正常界面，随后拍照仍报 SD 错误。卡再次插回电脑后仍以 msdos 挂载；原有录像、LRV、THM、诊断脚本、模式文件、已禁用的原厂更新目录均存在。与拍照失败后的完整备份逐项比较，除主机自身 `.fseventsd` 外，11 个既有文件 SHA256 全部一致；未出现照片或诊断日志。证据为 `build/logs/after-camera-format-*` 与 `build/logs/camera-format-comparison-*`。

因此菜单返回不等于完成格式化；本次没有产生预期的持久删除效果。停止将其称为“已成功格式化后仍失败”，也不要重复同样的拍照/格式化/刷卡循环。

源码事实：`scripts/patch_firmware.py` 的可选 `patch_rtos_no_sd_write` 会在五个 SD 写入/擦除函数入口直接返回 -1，包含 `AmbaSD_WriteSector`、`AmbaSD_Erase`、单块/多块写、CMD38 擦除。该行为与部分现象相容，值得核对实际安装固件，但没有读取相机 NAND，不能据此认定该补丁已经刷入。交接文档“当前应是 usb-wake”仍仅为推断；此前“更新失败”的屏幕提示也不能单独证明没有任何分区改变。

下一步应读回当前固件/分区来核对实际补丁状态，或通过可独立验证的卡读写对照区分故障。现有 USB command mode 枚举只证明入口存在，尚无安全读取 NAND 的已验证实现；不运行默认全擦写恢复脚本。

### 用户授权与备份环境准备

用户明确授权“通过已确认可用的 USB 底层入口，先读取、备份并核对实际固件，再恢复”，接受降级，优先解决不能更新的问题。后续恢复覆盖 loader/kernel/DSP 的范围已得到明确方向性授权，不应再次仅因原补丁范围限制反复请求同样授权；仍须满足用户要求的先备份、核对再恢复顺序。

已准备专用 RAM 备份环境，见 `diagnostics/usb-backup/README.md`。关闭默认自动刷写、远程 shell、卡脚本执行；NAND 以整片只读分区暴露，数据服务检查只读 flags。已构建原生 macOS arm64 USB 装载器与静态 ARM 读取程序，通过四项本机模拟测试；镜像和哈希清单在 `build/usb-backup-bootstrap/`。这些是离线准备结果，尚未在本机实际启动、读取 NAND 或建立备份。当前 USB 未连接相机，等待用户重新进入 command mode。

环境差异：本次 `.venv` 重建为 Python 3.10.22（交接旧值 3.10.11），PyUSB 1.3.1、libusb-package 1.0.30.1（requirements.txt 为 1.0.30.0）。已有 Docker 被启动但未找到 hero4-build 镜像；独立静态读取程序使用项目虚拟环境内 Zig 0.13.0 构建，不依赖 Homebrew。完整 webcam 构建校验仍未执行，不能声称已有模块已恢复或可组发布卡。

## 恢复工具的离线审查

来源：evilwombat/gopro-usb-tools，固定提交 `d1aa2bdf33710c79613a8cc461deebd88bac7ef9`。
源码、完整 HERO4 恢复包、initrd、提取的脚本和哈希存于 `build/recovery-audit/`。
整个仓库归档下载超时，`source.tar.gz` 不完整，不用于分析结论或执行。所需源码和两个镜像均另行下载。

1. `gpboot.c` 的 `--h4-recovery` 使用 `zImage-h4-recovery`，传入 `autoreflash`；启动参数把 NAND 分成 507008 KiB 固件区和只读校准区。
2. initrd 的 `/init` 启动 telnet root shell 与 DHCP，并在检测到 `autoreflash` 后调用 `/usr/bin/autoreflash.sh`。
3. `autoreflash.sh` 从卡读取 `h4-recovery.tgz`，还会写入卡上的 `update/hd4_update.txt` 和占位文件；直接使用普通更新包的后备路径被源码中的提前 `return 1` 禁用。
4. 恢复包 `recovery.sh` 核对 `/proc/mtd` 文本后倒计时 5 秒，对 `/dev/mtd0` 执行 `flash_eraseall`，再写 BST、PTB、BLD、PBA、RTOS、DSP、ROMFS、Linux、RootFS。
5. 脚本没有先备份 NAND、没有固件成员哈希检查、没有逐步检查擦写退出状态、没有写后回读验证；结尾无条件打印完成。因此不能把其“完成”提示当作成功证据。
6. 包含 `ptb-h4-v3.00.bin`；作者的 HERO4 恢复说明将其固件描述为 v3.00。不是本项目已核验的 v05.00.00 原厂更新包。当前相机分区及校准区边界尚未读取，不能仅凭工具声明保证校准数据安全。

审查期间未运行 gpboot、未向相机发送寄存器写命令、未加载恢复内核、未擦写 NAND。确认 USB 枚举不等于已建立备份或恢复能力。

## 与项目约定的冲突及下一步

- 交接文档的 USB 恢复建议不能直接转换成运行默认恢复脚本：默认脚本改写 loader、kernel、DSP，与既有固件修改范围冲突；其 root shell 服务也与项目“不引入 root shell/远程管理服务”的约定冲突。
- 默认恢复脚本缺少项目要求的逐文件 SHA256 刷前核验与可审查的写后验证。下载哈希只用于标识审查对象，不代表可以刷入。
- 优先利用仍可启动的现有固件，验证 SD 挂载钩子并收集分区、坏块/ECC、内核日志和更新相关状态；再据实际布局制定备份。诊断卡写日志仅适用于当前非 4K 固件，遇到 4K 标记须拒绝写卡。
- 如最终选择全量 NAND 恢复，必须明确其会覆盖引导器与当前系统、可能降级，取得相应授权；不能把“继续下一步”当作已同意完整擦除。

外部依据：
- https://github.com/evilwombat/gopro-usb-tools/tree/d1aa2bdf33710c79613a8cc461deebd88bac7ef9
- https://www.tapatalk.com/groups/goprouser/how-to-reflash-firmware-onto-a-bricked-hero4-camer-t23149.html

## USB backup attempt: 2026-11-11 23:19 onward

Amba 4255:0009 was present and bootstrap hashes matched backup-manifest.json. gpboot-backup exited 255 before DDR/RAM loading or NAND reads. Evidence: build/logs/usb-backup-boot-20261111T151959Z.log; build/logs/gpboot-first-sample.txt shows USBDeviceOpen/CacheConfigDescriptor blocking.

Independent read-only probe (build/logs/usb-open-debug-20261111.log) found the device but USBDeviceOpen returned 0xe00002d8 (kIOReturnNotReady in local SDK IOReturn.h), mapped to libusb -99. This is not evidence of permission denial. Enumeration is confirmed; actual command transport remains unverified. sudo -n required a password; no root device operation was performed. Both probe processes have exited. Await physical power disconnect and re-entry into command mode. NAND backup, installed firmware identification, and recovery remain incomplete. This supersedes the earlier preparation-stage statement that USB was disconnected.

Second physical reconnect: build/logs/usb-backup-boot-20261111T152454Z.log. New USB address 89/session 2394139883910 confirmed reconnection. All bootstrap hashes matched. USBDeviceOpen again returned kIOReturnNotReady at 51.28 s, exit 255, before loader transfers. User has only this Mac and a USB 2.0 hub; next test changes connection topology using that hub. This is an unverified compatibility experiment, not a proven fix. No NAND data obtained or written.

## Hub test retried: 2026-11-12 (Asia/Shanghai)

The first hub launch was not executed because automatic approval review hit a usage limit. User requested retry; approval now succeeded. Amba 4255:0009 was observed below GenesysLogic USB2.1 Hub at location 0x02130000, session 3050230987393. All backup-manifest hashes matched. Evidence: build/logs/usb-backup-hub-20261111T230032Z.log (UTC filename).

At 57.52 seconds libusb reported exclusive access held elsewhere, then returned a device handle; this is not proof of successful control transfers. gp_init_interface failed in libusb_reset_device with -5 (NOT_FOUND), exit 255, before DDR initialization or image loading. Sample build/logs/usb-hub-open-sample-20261112.txt places the wait in darwin_reenumerate_device/GetConfigurationDescriptorPtr/CacheConfigDescriptor. No matching GoPro/import/loader process or IORegistry UsbExclusiveOwner was identified; owner and root cause remain unverified. No NAND backup or firmware writes occurred. sudo -n still requires a password.

Added scripts/probe_usb_command_mode.py for open/close and a standard IN device-descriptor request only, logging effective UID and exact results. It does not reset, set configuration, load firmware, or issue vendor writes. OPEN_HANDLE_OK alone is not a transport pass; CONTROL_READ_OK requires a live 18-byte descriptor with matching VID/PID. Intended for user/admin comparison if needed.

Non-admin minimal probe completed: build/logs/usb-open-probe-20261111T230215728646Z.log, effective UID 501, device found, open failed with 0xe00002d8 after 20.21 seconds; the standard IN descriptor request was never reached. All device-access processes launched in this retry have exited. Next comparison requires user to run the same read-only probe with sudo locally; no password is requested in chat. This comparison does not assume the error is caused by permissions.

## Administrator comparison and native IOKit investigation (2026-11-12)

User ran the minimal Python probe with sudo. Log build/logs/usb-open-probe-20261111T230340216961Z.log confirms UID 0 and the same kIOReturnNotReady after 20.30 seconds. Elevation did not fix this libusb open path.

Apple's local SDK IOUSBLib.h documents DeviceRequestTO as usable without exclusive open for non-state-changing requests. Added diagnostics/usb-backup/probe_iokit.c. Native read-only experiment build/logs/usb-iokit-probe-20261112-first.log successfully returned the 18-byte device descriptor 120100020000004055420900000001020301, UID 501. Configuration descriptor header then timed out (0xe0004051, zero bytes), build/logs/usb-iokit-config-20261112.log. This does not establish vendor command transport.

Added native_usb.c and native-init.patch as an alternative transport for the previously audited backup loader. Separate build/usb-backup-native-20261112 keeps original artifacts unchanged. No exclusive open/reset/SetConfiguration/config descriptor lookup; validates one matching device and its descriptor. All camera payload hashes remain identical, new host executable and source hashes recorded in its backup-manifest.json. Unsupported arguments refused before USB; native source passes -Wall -Wextra -Werror syntax check. Upstream source compilation still has pre-existing unused/signedness/partial-initializer warnings. Runtime compatibility remains unverified.

Native loader attempt build/logs/usb-backup-native-20261111T230702Z.log passed descriptor validation but timed out on the FIRST DDR initialization vendor OUT request: write 0x14100000 to 0x701702b0, 0xe0004051, zero bytes reported; exited 1 immediately. Cannot prove a timed-out register write had no effect. No DDR test, RAM image loading, or NAND operations were reached. Follow-up native vendor IN read of the same DDR clock configuration register also timed out: build/logs/usb-iokit-vendor-20261112.log. USB.h defines 0xe0004051 as kIOUSBTransactionTimeout. Both IN and OUT command transport are still unverified; device identity reads alone are not a working recovery channel.

All attempts exited. Actual NAND firmware backup/identification/restoration remains NOT DONE. Next physical comparison should change the Mini-USB data cable or host/controller, rather than repeat identical power cycles. No evidence yet isolates cable, host/ROM compatibility, or camera hardware. Do not run upstream automatic recovery or claim the no-SD firmware hypothesis is proven.

## New Mini-USB cable comparison (2026-11-12)

User changed cable. Same GenesysLogic hub path 0x02130000, fresh session 3166363475904, Amba 4255:0009 at 480 Mbps. Read-only native probe log: build/logs/usb-new-cable-probe-20261112T002104Z.log. Device descriptor returned 18 correct bytes; fixed DDR-clock vendor IN request again timed out 0xe0004051, zero bytes. No writes or backup loader were attempted in this turn.

Probe reporting defect discovered: the old native probe returned exit 0 after a secondary request error. Its textual secondary_request status, not process exit 0, is the evidence of failure. Corrected source to return 6 on a secondary error/short transfer, print returned data on success, and correct the stale top comment claiming no vendor requests. Historical binaries/logs retained; do not interpret their exit status as a transport pass.

IORegistry showed an initial UsbExclusiveOwner AppleUSBHostCompositeDevice; later this owner property disappeared. It also showed user clients for ChatGPT PID 56738 and Google Chrome PID 79794, confirmed as the respective desktop app processes by ps. Snapshot: build/logs/usb-new-cable-clients-20261112.txt. Mere presence of user clients does not prove exclusive ownership or the cause of timeout. Next controlled comparison: user saves work and quits those two applications, keeping Codex open, then re-enters command mode. No process termination performed by agent. Actual firmware backup/recovery remains incomplete.

## Apps-closed comparison: explicit exclusive owner observed

User reported apps closed/reconnected. New session 3169889894430. Initial snapshot had no ChatGPT/Chrome clients and was still matching; first probe returned DEVICE_ABSENT before matching completed (build/logs/usb-apps-closed-probe-20261112T002324Z.log). After matching, a new read-only probe ran: build/logs/usb-apps-closed-ready-20261112T002352Z.log. Correct device descriptor succeeded, fixed DDR-clock vendor IN timed out 0xe0004051; corrected probe exit 6. No writes performed.

Post-probe IORegistry now explicitly states UsbExclusiveOwner = "pid 56738, ChatGPT" and IOUserClientCreator matches that same PID. Evidence saved in build/logs/usb-chatgpt-exclusive-20261112.txt. This is stronger than the earlier mere client presence. It establishes current exclusive ownership, but does not prove that it explains every earlier timeout. User must fully exit the independent ChatGPT app (not merely close its window) while keeping Codex open, then reconnect before another controlled test. Do not blame airportd or terminate system processes. No backup/recovery completed.

## Retry after full-exit instruction (2026-11-12)

Fresh USB session 3173534566313. Waited for IORegistry matching to finish before probing. Snapshot build/logs/usb-retry-state-20261112T002606Z.txt had ChatGPT under a NEW PID 32541 as a user client, but no UsbExclusiveOwner property at capture. This does NOT establish exclusive ownership for this retry. The user's exit report and changed PID are compatible with an app restart, but its cause is unknown. Do not continue asserting ChatGPT as the proven root cause.

Read-only probe build/logs/usb-retry-read-20261112T002606Z.log: correct 18-byte identity, fixed DDR register IN again timed out 0xe0004051, exit 6.

Added explicit --configure-zero-read option to probe_iokit.c (v3 binary), matching the original gp_init_interface's SET_CONFIGURATION(0) intent without requesting a reset. This option changes USB configuration state only; it is NOT fully read-only. No vendor OUT/register writes, DDR initialization, image loading, or NAND operations. Evidence build/logs/usb-config-zero-20261112T002650Z.log: standard SET_CONFIGURATION(0) returned success; following fixed DDR register IN still timed out, exit 6. Thus skipping this configuration step alone does not explain the observed vendor-read failure. v3 compiled with warnings treated as errors.

No loader was executed in this retry. NAND backup/installed firmware identification/restoration remain incomplete. Current Mac plus available cables/topologies/admin/native transports have not established vendor command communication. Next useful isolation is another physical Windows/Linux host, rather than assuming a firmware downgrade can bypass failed transport or repeatedly asking for identical power cycles. Alternative-host success is not yet verified.
