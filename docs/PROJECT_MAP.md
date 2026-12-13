# 工程地图：代码、脚本与产物

> 目的是让接手者三十秒内找到该改的文件，并知道哪些产物**已经过期不能再用**。
> 状态与下一步见 [`AI_HANDOFF.md`](AI_HANDOFF.md)，构建命令见 [`BUILD_AND_VERIFY.md`](BUILD_AND_VERIFY.md)。

---

## 1. 顶层目录

| 目录 | 作用 | 可否修改 |
|---|---|---|
| `src/` | 相机侧全部 C 代码（内核模块、用户态工具、RTOS payload） | ✅ 主战场 |
| `sdcard/` | **发布版** SD 卡脚本（`h4.sh`、`h4/webcam.sh`），组卡脚本的唯一来源 | ✅ |
| `sdcard-diag/` | **诊断版** SD 卡脚本，逻辑相同但把每步写进 `h4-diag.log` | ✅ |
| `scripts/` | 构建、组卡、打补丁、打包、主机侧工具（Python / shell） | ✅ |
| `tests/` | 离线单元测试（C + Python） | ✅ |
| `docs/` | 设计、逆向证据、实机调试、交接与 USB 恢复文档 | ✅ |
| `diagnostics/` | 独立诊断与 USB 底层恢复源码（`update-failure/`、`usb-backup/`、`usb-recovery/`） | ✅ |
| `firmware/v05.00.00/` | 原厂固件解包结果（rootfs、kernel config、原始成员） | ❌ 只读基线 |
| `upstream/hero4-webcam/` | 上游项目源码与笔记，仅作参考 | ❌ 只读 |
| `build/` | 全部构建产物、卡包、固件包、日志、抓包 | 只增，勿改历史 |
| `docker/` | `hero4-build` 镜像定义（交叉编译工具链 + 依赖） | 少改 |

---

## 2. 相机侧代码 `src/`

| 路径 | 规模 | 职责 |
|---|---|---|
| `src/ambarella_udc/ambarella_udc.c` | 2851 行 | Ambarella UDC 驱动补丁。EP0 setup 逐包追踪、悬起状态与 `USB_DEV_SUSP_STS` 交叉核对、未命名中断（`0x4`）撤销锁存并回调 `resume`、队列被拒时按端点打印。**USB 稳定性的核心。** |
| `src/h4_udc_dev/h4_udc_dev.c` | 小 | 注册 `ambarella-udc` 平台设备，把 UDC 挂到 gadget 框架上。 |
| `src/h4cam/h4cam.c` | 356 行 | UVC gadget 绑定、**配置/格式描述符**（`:190` 起为 frame-based H.264）、`fourk=1` 时切换为单帧 3840×2160（`:332`）。 |
| `src/h4cam/f_uvc.c` | 883 行 | UVC function：VC/VS 请求处理、`probe`/`commit`、`set_alt`、STREAMON/OFF。 |
| `src/h4cam/uvc_video.c` | 390 行 | 载荷头（2 字节：`[0]=2`，`[1]=EOH\|FID\|EOF`）与 bulk 发送。**改头部格式会同时影响主机解析。** |
| `src/h4cam/uvc_queue.c` / `uvc_v4l2.c` | 584 / 356 行 | V4L2 队列与 ioctl 层（原厂内核没有 V4L2 core，`videodev` 也得当模块编）。 |
| `src/h4uvc/h4uvc.c` | ~1310 行 | 相机侧主程序：默认直连内核 Generic Netlink `"streaming"`（4 MiB `SO_RCVBUF`、自提 `nice -20`、64 包非阻塞排空、IPC 丢包与 `ENOBUFS` 实时统计，可选 `--gpstream` 回退）、HTTP 预设（含 `{}\n` 校验与 4K `/status` 回读）、`sleep_guard`、`CSI 0x4d=13387` 核验、硬件 VBUS 拔线 3s 关机、`--4k` SPS/PTS 守卫、`:2324` 只读日志服务。 |
| `src/h4uvc/gp_ipc.h` + `gp_ipc.c` | 97 / 321 行 | GoPro 内核 `gp_ipc` Generic Netlink `"streaming"` 通道纯 C 协议封包/解析与 Linux 套接字客户端（绕过原厂 `gpStream` / `libgpipc.so` / UDP 环回）。 |
| `src/h4uvc/sps.c` | 371 行 | H.264 SPS 解析/改写（4K 校验用）。 |
| `src/h4uvc/ts-demux.c` | 185 行 | TS 解复用，取出 H.264 基本流。 |
| `src/h4csi/h4csi.c` | 110 行 | CSI 读写与探活工具（`ready`/`wait`/`get`/`set`，调用 `libcsi.so` 前先非阻塞 `mq_open("/to_gpnet")` 防崩溃）。 |
| `src/h4dash/h4dash.c` + `state.h` + `json.h` | 309 / 47 / 131 行 | 行车记录控制器与 `--prepare-webcam`：支持 `{}\n` / `{"status":"0"}` / `{"status":0}` 响应、`/to_gpnet` 探活、`0x43=1` 保活、USB 模式退出、手动电池开机防误关机与 `/status` 回读校验。 |
| `src/rtos4k/stream.c` + `gates.S` + `stream.ld` | 135 / 157 / 53 行 | 注入到 RTOS 隔离 `test_btree` 槽位（`0x03a1c6a8..0x03a1cea0`）的运行时门控双模式 ARM payload（`g_4k_mode @ 0x040e4f00` 武装后阻断 5 路 SD 写/擦除并接通 4K 主编码器 → 内存 TS），由 `scripts/rtos4k.py` 打包。 |

---

## 3. SD 卡脚本

| 文件 | 说明 |
|---|---|
| `sdcard/h4.sh` | 挂载钩子入口。先检测 `UPDATE/` 存在即退出 → 读 `hero4-mode` → 校验 → 单实例锁 → 拷到 `/tmp/hero4-runtime.$$` → 分派。 |
| `sdcard/h4/webcam.sh` | `h4csi wait 30` → `h4dash --has-vbus` 硬件 VBUS 门控（纯电池开机直接退出保持原厂）→ 统一固件下发 `CSI 0x43=75` 武装并轮询确认 `CSI 0x4d=13387`（失败则 fail-closed 退出）→ 写 `/tmp/hero4-4k-no-sd` → insmod 7 模块 → `ifconfig usb0 169.254.77.1` + `iptables` 放行 `usb0:2324` → `h4uvc --4k -p` 常驻（拔 USB 线 ≥3s 返回 `rc=42` 安全关机退出，否则 2 秒后重来）。无 `set -e`。 |
| `sdcard-diag/h4.sh`、`sdcard-diag/h4/webcam.sh`、`sdcard-diag/h4/status.sh` | 与发布版逻辑相同（含 `UPDATE/` 避让与 4K 武装握手）；`dashcam` 写卡根 `h4-diag.log`，**统一固件的 4K `webcam` 强制仅写 `/tmp/hero4-diag.log`（零卡写入，经 `:2324/diag` 读取）**；`status.sh` 同时探活 `CSI 0x43` 与 `0x4d`。 |

`hero4-mode` 是**卡根目录**文件，内容必须精确为 `dashcam` 或 `webcam`（示例在 `examples/`）。

---

## 4. 构建与工具脚本 `scripts/`

### 4.1 构建（容器内，`--platform linux/amd64`）

| 脚本 | 产物 | 依赖 |
|---|---|---|
| `build_all.sh` | 全链路入口：建镜像、建卷、核对内核提交 `f30fd5b`、依次调下面 6 个构建脚本 + `check_uvc_control.sh` + `verify_build.py` | 需要 `firmware/v05.00.00/kernel.config` |
| `build_modules.sh` | `build/modules/` 的通用内核模块（`usb-common`、`udc-core`、`libcomposite`、`g_ether` 等） | 内核树卷 `hero4-rea-linux` |
| `build_udc.sh` | `build/modules/ambarella_udc_h4.ko`、`h4_udc_dev.ko` | 卷 `hero4-rea-linux:/work` + 仓库挂载 |
| `build_h4cam.sh` | `build/modules/h4cam.ko`（同时产出 `videodev.ko`） | 同上 |
| `build_h4uvc.sh` | `build/tools/h4uvc` | 只需挂仓库 |
| `build_tools.sh` | `build/tools/h4csi`、`build/tools/h4dash`（链接原厂 `libcsi.so` + `librt.so.1`，glibc 2.17、soft-float） | 需要 `rootfs-safe` |
| `build_rtos4k.sh` | `build/rtos4k/stream.elf`、`stream.bin`（1,392 B 运行时门控双模式 RTOS payload，支持 `CSI 0x43=75..78` 选档） | 只需挂仓库 |

### 4.2 校验与产物组装

| 脚本 | 用法 | 说明 |
|---|---|---|
| `verify_build.py` | `.venv/bin/python scripts/verify_build.py` | 写 `build/module-check.json`；检查缺失符号、vermagic、glibc 版本、用户态未解析符号。**组卡前必须全绿。** |
| `assemble_card.py` | `python3 scripts/assemble_card.py build/card-<新名>` | 从 `sdcard/` + 已校验二进制组装发布卡；目标目录必须不存在。 |
| `make_diag_card.py` | `python3 scripts/make_diag_card.py build/card-diag-<新名>` | 同上，但脚本取自 `sdcard-diag/`。 |
| `make_test_bundle.py` | `python3 scripts/make_test_bundle.py build/bundle-<日期>` | 把固件、两种卡、手册、主机采集脚本打成可转发包（含 `SHA256SUMS.txt`）。 |
| `make_release.sh` | — | 正式发布产物打包。 |
| `run_checks.sh` | `bash scripts/run_checks.sh <stock-UPDATE.zip>` | 跑全部 C 测试 + Python 单测 + shell 语法检查 + `verify_build.py`。 |

### 4.3 固件补丁

| 脚本 | 说明 |
|---|---|
| `patch_firmware.py` | 默认构建**统一 TF-安全双模式固件**（USB1 启动门、`UPDATE/` 避让 SD 挂载钩子、运行时武装 4K + 5 路 SD 禁写）；可选 `--usb-wake-only`；已禁用并拦截会导致 TF 刷机锁死的旧 `--no-sd-write`/`--webcam-4k`。 |
| `rtos4k.py` | 校验并注入 `src/rtos4k/` 双模式 ARM payload 与 14 处运行时门控分支钩子。 |
| `prepare_firmware.py` | 解包原厂 UPDATE zip 到 `firmware/v05.00.00/`。 |
| `fwunpack.py` / `analysis_image.py` | 镜像解析辅助。 |
| `update_package.py` | 生成/校验 UPDATE 包结构。 |

### 4.4 主机侧（macOS）

| 脚本 | 用法 | 说明 |
|---|---|---|
| `uvc_raw_macos.py` | `info` / `stream --seconds N --out X.h264` | 用户态 UVC 状态机，绕开 AVFoundation。`stream` **需要 `sudo`**（从 `UVCAssistant` seize VS 接口）。崩溃后设备对 libusb 不可见，需拔插 USB。 |
| `usb_watch_macos.py` | `-i 0.4 -o log` | 轮询 `ioreg`，输出带时间戳的枚举/掉线事件，标注 `2672:000e` 与 `1d6b:0104`。 |
| `fetch_camera_log_macos.py` | `--all --out DIR` | 从 `169.254.77.1:2324` 取 `/diag`、`/log`、`/udc`（只在 4K 固件下有日志服务时可用）。 |
| `uvc_probe_macos.sh`、`collect_uvc_linux.sh`、`collect_uvc_windows.ps1` | — | 旧的主机侧采集脚本（AVFoundation 路径对 H.264 无效，仅作参考）。 |
| `check_uvc_control.sh` | — | 描述符/UVC 控制项的快速检查。 |

### 4.5 USB 底层探针与 Windows 原厂恢复（2026-12-11 实机通过）

| 脚本 / 源码 | 用法 / 职责 |
|---|---|
| `scripts/probe_usb_windows.py` | Windows 只读最小探针：验证 `4255:0009` 设备/配置描述符与 DDR 时钟寄存器 `0x701702B0` |
| `scripts/gpboot_h4_windows.py` | Windows `ctypes` 直调 `libusb_control_transfer` 的 1:1 上游装载器（`--ddr-test-only`、`--h4-backup`、`--custom-ram`，刷前逐文件核对 SHA256） |
| `scripts/pack_audited_recovery_initrd.py` | 使用 Zig 0.13.0 编译静态 ARM `diagnostics/usb-recovery/netpipe.c`，打包去除 telnet/autoreflash 的已审计恢复 initrd（`build/win-recovery-bootstrap/`） |
| `scripts/run_audited_recovery_windows.py` | 经 USB 以太网 `10.9.9.1` 备份只读 `mtd1` 校准区、上传 `h4-recovery.tgz`、实时跟踪全 9 分区擦写与 `nanddump` 回读 SHA256 校验 |
| `scripts/win_run_recovery.ps1` | Windows 一键编排脚本：引导恢复 Linux → 等待 RNDIS 上线配 `10.9.9.2/24` → 运行 `run_audited_recovery_windows.py` |
| `diagnostics/usb-recovery/{init,netpipe.c}` | 相机端 RAM 恢复脚本与极简定点 TCP 传输工具（无 shell） |

---

## 5. 产物目录：哪个能用

### 5.1 二进制基线（2026-12-13 统一双模式 `-br16 / -r13` 构建）

| 文件 | SHA256 前缀 |
|---|---|
| `build/tools/h4csi` | `20511294…` |
| `build/tools/h4dash` | `63b6de04…`（`-r9` 循环录像改为 5 分钟 `setting 6=1`，含 `--has-vbus` 硬件 VBUS 门控） |
| `build/tools/h4uvc` | `00445698…`（`-r13` 新增直连内核 Generic Netlink `"streaming"` 绕过 `gpStream`，4 MiB `SO_RCVBUF`，64 包非阻塞排空，保留 `--gpstream` 回退；`-r8` 硬件 VBUS 拔线 3s 关机 `rc=42`） |
| `build/modules/ambarella_udc_h4.ko` | `2641806d…`（`-r7/-r8` 含 Win11 bulk 重开 `ep85` 防卡死修复） |
| `build/modules/h4cam.ko` | `8ebf1459…`（`-r7/-r8` 含 UVC 1.1 12 B Processing Unit + `-ESHUTDOWN` 不 halt 修复；`-r14` 上调 `dwMaxBitRate=60 Mbps`） |
| `build/rtos4k/stream.bin` | `a60d8fa6…`（1,468 B，支持 `CSI 0x43=75..81` 8/16/24/30/40/45/60 Mbps + 运行时 `N=30` GOP 优化） |

### 5.2 卡包

| 目录 | 状态 |
|---|---|
| `build/card-unified-20261213-r15/` | ✅ **最新最终正式发布卡包（默认 30 Mbps + `N=30` GOP）**：含 `h4cam.ko`（`8ebf1459…`, `dwMaxBitRate=60 Mbps`）、`h4uvc`（`00445698…`, 直连内核 Netlink）与稳态四档 `hero4-bitrate`（`8/16/24/30`，默认 `30` Mbps，超 `38.38 Mbps` 物理上限值自动回退 `30`）；无后台 `status.sh` 采样 |
| `build/card-diag-unified-20261213-r15/` | ✅ **最新诊断卡包（与 `-r15` 同基线，默认 30 Mbps）**：4K `webcam` 零写卡仅写 `/tmp`，`dashcam` 写 `h4-diag.log` |
| `build/card-unified-20261213-r14/` | 方案 2 摸顶测试卡包（放开 40/45/60 Mbps 实测出 `38.38 Mbps` 硬件物理上限 H23，已由 `-r15` 取代） |
| `build/card-diag-unified-20261213-r14/` | 方案 2 摸顶诊断卡包（已实机验收 `30M N=30` 并测出 `38.38 Mbps` 上限，已由 `-r15` 取代） |
| `build/card-unified-20261213-r13/` | ✅ **已实机验证高码率卡包（16 / 24 / 30 Mbps 全部实机端到端通过）**：`h4uvc`（`00445698…`）直连内核 Generic Netlink `"streaming"` 彻底绕过 `gpStream` 与 UDP 环回（8 MiB 内核 `SO_RCVBUF` + 64 包非阻塞排空），配合 `-br16` 固件与卡根 `hero4-bitrate`（`16`/`24`/`30`）三档均零丢包、全帧硬解通过 |
| `build/card-diag-unified-20261213-r13/` | ✅ **最新诊断卡包（已实机验证 16 / 24 / 30 Mbps 全档位端到端通过）**：4K `webcam` 零写卡仅写 `/tmp`，`dashcam` 写 `h4-diag.log` |
| `build/card-unified-20261212-r12/` | ✅ **已实机验证稳定卡包**（8 Mbps `CSI 0x43=75`，走传统 `gpStream` 路径） |
| `build/card-diag-unified-20261212-r12/` | 统一双模式 `-r12` 诊断卡包 |
| `build/card-unified-20261212-r11/` | 16 Mbps 实机诊断卡包（确认 4 MiB `rmem_max` 后 `gpStream` 仍受限于 ~9.5 Mbps；同卡配 `hero4-bitrate=8` 实机通过） |
| `build/card-unified-20261212-r10/` | 多档码率初版卡包（默认 16 Mbps，已由 `-r12` 取代） |
| `build/card-unified-20261212-r9/` | ✅ 已实机验证的 5 分钟循环统一双模式发布卡（已被 `-r12` 取代） |
| `build/card-diag-unified-20261212-r9/` | 统一双模式 `-r9` 诊断卡（已被 `-r12` 取代） |
| `build/card-unified-20261212-r8/` | ✅ **已全部实机通过**（20 分钟循环版 `h4dash` + Win11 UVC 1.1 + 10/10 重开 + `webcam` VBUS 纯电池保护与拔线 3s 关机） |
| 旧 `card-diag-4k/`、`card-webcam-4k-r2/`、`card-usb-wake-*` 等 | ❌ 已过期 |

> 规则：`build/card-*` 是**快照**，`sdcard/` 才是唯一源。任何要上机的卡都应当场重建，不要发旧快照。

### 5.3 固件包

| 目录 | 改动 | 状态 |
|---|---|---|
| `build/firmware-unified-20261213-gop30-br60/` | **最终方案 2 统一固件（GOP `N=30` + 多档码率）**（`camera_firmware.bin` `a63e5845…`，`CSI 0x43=75..81` → 8–60 Mbps，`N=15→30` 消除半 GOP 冗余 I 帧） | ✅ **已实机 TF 卡刷入并通过 `30M N=30` 端到端验收（436/436 零错硬解）及 45/60M 物理摸顶（`38.38 Mbps` 上限 H23）** |
| `build/firmware-unified-20261212-br16/` | **多档码率统一固件**（`camera_firmware.bin` `2542262d…`，`CSI 0x43=75..78` → 8/16/24/30 Mbps） | ✅ **已实机刷入并通过 8 / 16 / 24 / 30 Mbps 全部四档端到端验证**（16/24/30 配 `-r13` 直连 Netlink 均零丢包、VideoToolbox 零报错硬解） |
| `build/firmware-unified-20261212/` | **统一 TF-安全双模式**（`camera_firmware.bin` `372a6d51…`，开机全原厂写卡 + `UPDATE/` 避让 + 运行时武装 4K 零写卡） | ✅ **已实机刷入并通过阶段 1–4 全部核心验收（含二次 TF 刷机与 Win11 10 分钟 A5）** |
| `build/firmware-stock-restore-20261111/` | 原厂 v05.00.00 完整镜像 | ✅ 2026-12-11 USB 恢复到 v03.00 后经 TF 卡成功刷入 |
| 旧 `firmware-usb-wake/`、`firmware-no-sd-write/`、`firmware-webcam-4k/` | 历史产物；其中旧 `--no-sd-write` 与 `--webcam-4k` **会锁死 TF 卡刷机**（见 `TF_UPDATE_FAILURE_ROOT_CAUSE.md`） | ❌ **严禁再刷旧禁写包** |

### 5.4 证据

| 路径 | 内容 |
|---|---|
| `build/logs/h4-diag-2026-10-18.log` | 第 4 会话（旧卡，`0x43` 在挂载时 assert） |
| `build/logs/h4-diag-2026-10-19-macos.log` | 轮次 7 相机日志（枚举稳定 500 秒、0 条 UVC 类请求） |
| `build/logs/h4-diag-2026-10-19-macos-run2.log` | 轮次 7 第二次 |
| `build/logs/usb-watch-2026-10-19.log` | 主机侧 USB 枚举时间线 |
| `build/logs/usb-desc-2026-10-19.txt` | 设备描述符快照 |
| `build/capture/uvc-1080p.h264` | 唯一一份取流样本（848×480 @25） |
| `build/capture/stream-root.log` | 取流成功那次的完整输出 |
| `build/logs/nand-metadata-20261211-225146/` | 2026-12-11 只读 RAM Linux 读回的真实 NAND 几何、坏块表、内核日志与原在片 PTB（`data-000.bin`） |
| `build/logs/windows-recovery-20261211T150552Z/` | 2026-12-11 USB 底层恢复全套证据：`camera-recovery.log`、`recovery-summary.json`、只读校准区备份 `mtd1-calibration.bin`（17 MiB）及 Windows 探针/DDR/引导日志 |
| `build/logs/h4-diag-dashcam-20261212-r4-pass.log` | 2026-12-12 阶段 2 硬件 VBUS 行车记录与断电安全关机实机全绿日志 |
| `build/capture/uvc-4k-20261212.h264` | 2026-12-12 macOS 实机抓取的 10.2s 4K 码流（300 帧 `29.55 fps / 8.06 Mbps`，High@5.1 3840×2160） |
| `build/logs/win11-a5-10min-20261212.log` | 2026-12-12 Windows 11 Build 26100 免驱 10 分钟 A5 稳态实测日志（17,985 帧 `29.975 fps / 7.99 Mbps / 571.71 MiB`，全量解码 0 报错） |
| `build/logs/win11-reopen-10x-r8-20261212.log` | 2026-12-12 `-r8` Windows 11 连续 10 次开关流 + 两轮选择性挂起（15s/20s）恢复 10/10 全绿压测日志 |
| `build/logs/r13-16m-boot/camera-diag.log` | 2026-12-13 `-r13` 直连 Generic Netlink 16 Mbps 相机侧 130 s 实测日志（3,900 帧 `29.97–30.01 fps / 15.96–16.06 Mbps`，`dropped=0, ipc_gaps=0, enobufs=0`） |
| `build/capture/uvc-4k-16m-r13.h264` | 2026-12-13 `-r13` 16 Mbps macOS 端到端 USB UVC bulk 实抓码流（15.0 s / 447 完整帧 `29.78 fps / 15.93 Mbps`，15/15 完整 IDR，VideoToolbox 447/447 零报错硬解） |
| `build/logs/r13-24m-boot/camera-diag.log` | 2026-12-13 `-r13` 直连 Generic Netlink 24 Mbps 相机侧 60 s 实测日志（1,800 帧 `29.94–30.00 fps / 23.97–24.00 Mbps`，0 丢包） |
| `build/capture/uvc-4k-24m-r13.h264` | 2026-12-13 `-r13` 24 Mbps macOS 端到端 USB UVC bulk 实抓码流（15.1 s / 435 完整帧稳态 `~24.0 Mbps`，15/15 完整 IDR，VideoToolbox 435/435 零报错硬解） |
| `build/logs/r13-30m-boot/camera-diag.log` | 2026-12-13 `-r13` 直连 Generic Netlink 30 Mbps 相机侧 70 s 实测日志（2,100 帧 `29.97–30.01 fps / 29.96–30.05 Mbps`，0 丢包） |
| `build/capture/uvc-4k-30m-r13.h264` | 2026-12-13 `-r13` 30 Mbps (`N=15`) macOS 端到端 USB UVC bulk 实抓码流（15.0 s / 432 完整帧稳态 `~30.0 Mbps`，14/14 严格 30 帧 GOP，最大单帧 654.7 KB，VideoToolbox 432/432 零报错硬解） |
| `build/logs/r14-30m-gop30-boot/camera-diag.log` | 2026-12-13 `-gop30-br60` + `-r14` 30 Mbps (`N=30`) 相机侧 70 s 实测日志（2,100 帧 `29.92–30.04 fps / 29.89–30.04 Mbps`，0 丢包） |
| `build/capture/uvc-4k-30m-gop30-r14.h264` | 2026-12-13 `-gop30-br60` + `-r14` 30 Mbps (`N=30`) USB UVC bulk 实抓码流（436/436 零错硬解，第 15 帧冗余 I 帧 `528→107 KB` 消除，IDR `+20%`、P 帧 `+13–14%`） |
| `build/logs/r14-45m-gop30-boot/camera-diag.log` | 2026-12-13 `-gop30-br60` + `-r14` 45 Mbps 摸顶日志（实测 300 帧耗时 11.70 s = **`25.64 fps / 38.38 Mbps`** 精准证实 RPMSG/Linux 排空上限 H23） |
| `build/logs/r14-60m-gop30-boot/camera-diag.log` | 2026-12-13 `-gop30-br60` + `-r14` 60 Mbps 摸顶日志（未过热，12.3 s 积压溢出停流，与 `38.38 Mbps` 物理上限完全吻合） |

---

## 6. 关键常量速查

| 常量 | 值 | 出处 |
|---|---|---|
| 自定义 USB 身份 | `1d6b:0104` | `src/h4cam/h4cam.c` |
| 原厂身份 | `2672:000e` | 原厂固件 |
| 相机侧 IP | `169.254.77.1/16`（`usb0`） | `sdcard/h4/webcam.sh` |
| 日志服务端口 | `2324`（`/diag`、`/log`、`/udc`） | `src/h4uvc/h4uvc.c` |
| 统一固件能力标记 | `/tmp/hero4-fw-unified`，内容 `1` | `scripts/patch_firmware.py` |
| 4K 运行时武装标记 | `/tmp/hero4-4k-no-sd`，仅在 RTOS ACK `CSI 0x4d=13387` 后写入 | `sdcard/h4/webcam.sh` |
| RTOS 4K 武装/确认 CSI | 触发 `0x43 = 78` (`0x4e`，`-r15` 默认 30 Mbps；安全档 `75..78` = 8/16/24/30 Mbps + `N=30` GOP)；RTOS ACK `0x4d = 13387` (`0x344b`)；易失标志 `@ 0x040e4f00` | `src/rtos4k/` |
| 运行时目录 | `/tmp/hero4-runtime.$$` | `sdcard/h4.sh` |
| 单实例锁 | `/tmp/hero4-mode.lock`（内含 `pid`） | `sdcard/h4.sh` |
| CSI 防挂起标志 | `0x43` = `CSI_PREVENT_RTOS_DEEP_SLEEP` | `docs/REVERSE_ENGINEERING.md` |
| 4K 目标规格 | 3840×2160、30000/1001、默认 **30 Mbps + `N=30` GOP**（实测物理上限 `38.38 Mbps`；可选 `hero4-bitrate` = `8/16/24/30`） | `docs/4K30_INVESTIGATION.md` |
| 实测码流 | 848×480、Main/3.0、约 25 fps、8.04 Mbps | `build/capture/uvc-1080p.h264` |
