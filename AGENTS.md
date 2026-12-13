# AGENTS.md — 接手本仓库的 AI 代理入口

本文件只有一页，作用是把你导向正确的文档，并立刻告诉你哪些事不能做。
完整交接见 [`docs/AI_HANDOFF.md`](docs/AI_HANDOFF.md)。

## 这是什么

对 GoPro HERO4 Black（HD4.02，原厂固件 v05.00.00）的反向工程与改造：用**统一 TF-安全双模式固件补丁** + 自研 UVC gadget，
支持：
1. USB 通电自动开机并进入行车记录（`hero4-mode=dashcam`，5 分钟循环录像 + 断电 3 秒停录安全关机）；
2. USB 通电自动开机并作为 4K 免驱 USB 摄像头使用（`hero4-mode=webcam`，运行时武装 4K30 主编码器 → 内存 TS → UVC bulk，**全程零 SD 写入**），且不破坏 TF 卡刷机与回滚能力。

相机侧代码基于上游 `hero4-webcam`（GPL-2.0）。仓库 `upstream/` 是只读参考资料，不要改。

## 五条硬约束（违反即方案作废）

1. **4K 不得写 SD 卡。** 不接受"先录到卡再转发"或任何卡片落盘兜底（含诊断日志也仅写 `/tmp` 经 `:2324` 读取）。
2. **`hero4-mode` 是卡根目录的精确文件名，内容精确为 `dashcam` 或 `webcam`。** CRLF、空格、BOM 都导致不启动。
3. **不得在 `/to_gpnet` 未就绪时调用 `libcsi.so`。** 否则 `gpMbox_txopen` 会 assert 并**带走整个进程组**（已两次实测）。`h4csi` 与 `h4dash` 现已通过 `mq_open("/to_gpnet", O_WRONLY | O_NONBLOCK)` 前置探活保护。
4. **总线挂起时"没有 UVC 类请求"不等于"主机没打开摄像头"。** `Bussuspend` 下 `ambarella_udc_queue()` 对所有请求返回 `-ESHUTDOWN`，请求根本到不了设备。
5. **刷机前逐文件核对 SHA256 与 `patch-manifest.json`。** 未核对过的包不得刷入；且严禁使用旧版开机无条件禁止 SD 写入的固件（已证实锁死 TF 卡刷机，见 `docs/TF_UPDATE_FAILURE_ROOT_CAUSE.md`）。

## 当前状态（2026-12-12 阶段 1–4 全部核心需求与 `-r8` 体验加固实机验收通过）

| 环节 | 状态 |
|---|---|
| TF 卡刷机锁死根因 | ✅ **已 100% 证实（2026-12-12）**：在片 PTB CRC32（`PRI=0xf9b24f44 / RFS=0xea1f7e7e`）+ RTOS `fwsm.c`/`PrFILE2` 反汇编证明系旧 `--webcam-4k` 无条件 SD 写门所致，见 `docs/TF_UPDATE_FAILURE_ROOT_CAUSE.md` |
| 统一 TF-安全双模式固件 | ✅ **已实机刷入并验证可二次 TF 刷机（2026-12-12）**：`build/firmware-unified-20261212/`（`camera_firmware.bin` SHA256 `372a6d51…`）实测刷入、原厂拍照/删除、自动清理 `UPDATE/`、插卡/无卡 USB1 自动开机、统一固件上二次 TF 卡刷机全部通过 |
| dashcam 模式（需求 1） | ✅ **已实机通过（2026-12-12，`-r4` 硬件 VBUS 检测；`-r9` 改为 5 分钟循环）**：`h4dash` 通过只读 `/dev/mem` 读取 Ambarella A9 `VIC_RAW_STA_REG`（`0x60003008` bit 0），解决原厂 RTOS 开机不初始化 `CSI 0x3d` 且录像暂停充电导致 `/status["2"]` 掉回 `3` 的问题；实测纯电池待机/手动录像零干扰、USB 自动开录循环录像（`-r4` 20m 实测 22.25s `G0110048.MP4`，`-r9` 已按原厂 `settings.json` 改为 `setting 6=1` 5 分钟循环）、手动按停 14.66s 不抢录、拔线 3.35s 停录封包（15.64s `G0120049.MP4`）+ 空闲 2.10s 安全关机全部通过（日志 `build/logs/h4-diag-dashcam-20261212-r4-pass.log`） |
| 4K 主码流零写卡（需求 2，A1–A5 + `-r8` + OBS） | ✅ **全部实机通过（2026-12-12，macOS + Windows 11 26H2 + OBS Studio 33.0.3）**：A1（`CSI 0x43=75 → 0x4d=13387` 精确武装 + `/status` 4K30 Wide）、A2（UVC 1.1 12 B Processing Unit 修复后，Windows 11 系统自带 `usbvideo.inf` 免驱枚举 `Status: OK`，DirectShow 识别 `3840x2160 @29.97 bt709`）、A3（macOS 300/300 硬解 + Win11 60s 1800 帧 `8.00 Mbps` 零解码错 + **OBS Studio 33.0.3 DShow 4K30 NVDEC 硬件解码实景预览 29.970 fps / 0 跳帧 / 1.5–2.0% CPU**，日志 `build/logs/win11-obs-33-4k-preview-20261212.log`）、A4（4K 会话零视频/零日志写卡）、A5（Win11 10 分钟 `17,985 帧 / 29.975 fps / 7.99 Mbps / 571.71 MiB`，全量解码 0 错，日志 `build/logs/win11-a5-10min-20261212.log`）、**`-r8` 三项加固全通过**：① Windows 10/10 连续开关流 + 两轮选择性挂起（15s/20s）恢复零卡死（日志 `build/logs/win11-reopen-10x-r8-20261212.log`）；② 纯电池手动开机零干扰（不锁写卡/不切模式）；③ 4K 模式下直接拔 USB 线 3 秒自动关机且不重醒 |
| **SD 刷机通道 & USB 底层救砖** | ✅ **均已实机打通（2026-12-11 / 2026-12-12 / 2026-12-13）**：当前相机已刷入最终统一双模式固件 `build/firmware-unified-20261213-gop30-br60/`（`a63e5845…`，`N=30` GOP + 7 档 `8–60 Mbps`），配套最新正式发布卡 `build/card-unified-20261213-r15/`（直连 Generic Netlink，**默认 30 Mbps + `N=30` GOP**，可选 `8/16/24/30`）；USB 线刷约 3 分钟兜底见 `docs/USB_RECOVERY_GUIDE.md` |

**4K 高码率与方案 1 / 方案 2 完整实机结论（2026-12-13）**：
- **方案 1（`-r13` 直连内核 Netlink，D21）**：彻底绕过原厂 `gpStream` / `libgpipc.so` 的 ~9.5 Mbps 天花板（H22），实机端到端零丢包通过 **16 / 24 / 30 Mbps** 全三档（VideoToolbox `3840x2160` 100% 零报错硬解）。
- **方案 2（`-gop30-br60` + `-r14/-r15`，D22 / H23，已实机刷入并验收）**：反汇编 `0x03a64318`/`0x03a62684` 后在武装时将 4K30 GOP `N`（`0x03eec578`/`0x03eec58c`）由原厂 `15` 调为 `30`（`IdrInterval = 30/30 = 1`，保持稳定 CBR）：① **30 Mbps + `N=30` 实机完胜**：相机侧 70 s `2,100` 帧稳态 `29.92–30.04 fps / 29.89–30.04 Mbps`（0 丢包），USB 15 s `436/436` 帧（14/14 严格 30 帧 GOP）VideoToolbox 零报错硬解；与同 30M `N=15` 直接对比，第 15 帧 `528 KB` 冗余非 IDR I 帧彻底消失（变为 `107 KB` P 帧），IDR 均值 `+20%`（`514→617 KB`），其余 P 帧 `+13–14%`（`~93→~105 KB`，原 8 Mbps 时约 20 KB），非 IDR 单帧峰值骤降 74%（`654.7→169.3 KB`）（证据 `build/logs/r14-30m-gop30-boot/` 与 `build/capture/uvc-4k-30m-gop30-r14.h264`）；② **精准摸出硬件物理上限 `38.38 Mbps`（H23）**：实测 60 Mbps 约 12.3 s 积压停流、45 Mbps 实测 300 帧（53 MB）耗时 11.70 s = **`25.64 fps / 38.38 Mbps`**（`ipc_gaps=0, enobufs=0`，证明单核 ARM Linux 3.8 + RTOS TS/RPMSG 排空上限为 `~38.4 Mbps`）并于 ~32.7 s 触发 `status[43]=32` 停流；③ **Windows 11 + OBS 33.0.3 长稳实测通过**：`-r15` 正式卡带电池 22 min（`39,120` 帧）及**拔电池纯 USB 供电 24 min（`42,633` 帧、`0/42,633` 跳帧、精确 `29.970 fps`、`1.21–1.92 ms` 渲染、`1.84–2.10%` CPU、零新增解码错、零掉压/热断流，DirectShow `30.00 Mbps` `421/421` 帧 0 错硬解**，日志 `build/logs/win11-obs-30m-gop30-nobat-20261213.log`）。因此 **`30 Mbps + N=30` 为最优甜点档（留有 ~22% CPU/IPC 余量）**，`-r15` 正式卡已将**默认码率定档为 30 Mbps（`CSI 0x43=78`）**，仅放行稳态档位 `8/16/24/30`。

可选后续：Linux 6.x `uvcvideo` 抽检，以及双模式 20 次电源循环 / 2 小时热稳与 5 分钟循环录像跨窗覆盖耐久验证。

## 先读什么

| 想知道 | 读 |
|---|---|
| **旧固件为什么锁死 TF 卡刷机 + 新统一安全双模式设计** | `docs/TF_UPDATE_FAILURE_ROOT_CAUSE.md` |
| **TF 卡不能刷机时如何用 USB 线救回原厂（含六大避坑经验）** | `docs/USB_RECOVERY_GUIDE.md` |
| 项目目标、已验证事实、当前状态、下一步 | `docs/AI_HANDOFF.md` |
| 代码/脚本/产物分别在做什么，哪些已过期 | `docs/PROJECT_MAP.md` |
| 怎么构建、怎么校验、怎么组卡、怎么打包 | `docs/BUILD_AND_VERIFY.md` |
| 为什么这样设计，哪些假设已经被证伪 | `docs/DECISIONS_AND_DEAD_ENDS.md` |
| 实机调试全过程与逐轮日志结论 | `docs/HARDWARE_DEBUG.md` |
| 4K 主码流的离线实现与验证边界 | `docs/4K30_INVESTIGATION.md` |
| 逆向证据与调用路径 | `docs/REVERSE_ENGINEERING.md` |

## 三条自检命令（不接触相机）

```sh
.venv/bin/python scripts/verify_build.py          # 无缺失符号 / 无错误 vermagic / glibc 符合
bash scripts/run_checks.sh firmware/UPDATE.zip    # 全部 C ASan/UBSan + Python 单测 + sh -n + verify_build
for f in sdcard/h4.sh sdcard/h4/*.sh sdcard-diag/h4.sh sdcard-diag/h4/*.sh; do sh -n "$f"; done
```

改完相机侧代码后，`verify_build.py` 必须保持全绿再组卡：`assemble_card.py` 会直接读取
`build/module-check.json`，校验不通过就拒绝组卡。

## 在这个环境里不要做

- **不要删除 `/Volumes/**` 下的文件**：sandbox 会拦截 `file-delete`。清理 `._*`、清空目录等操作交给用户在自己的终端执行
  （`dot_clean -m /Volumes/<VOL>/UPDATE`）。
- **不要改写已存在的 `build/card-*` 目录**：组卡脚本拒绝覆盖，一律用新目录名重建。
- **不要用 `rm -rf`、`git reset --hard` 之类的操作处理用户数据**；`build/logs/` 里的历史日志是证据，只增不删。
- **不要用 uptime 或重复 PID 判断相机是否重启过**：Linux 是从休眠镜像恢复的，`/proc/uptime` 跨"关机"延续。

## 写代码时的既有约定

- 相机侧 shell 是**很老的 sh**：无 `mktemp`、无 `timeout`、无算术 `$(( ))` 依赖，`set -e` 会掩盖首个失败。
  脚本按线性、每步编号（`S..`/`W..`/`T..`）的写法，出错能定位。
- 相机侧日志默认在 `/tmp`（掉电即失）。`dashcam` 诊断卡写入卡根 `h4-diag.log`；**统一固件的 4K `webcam` 模式下绝不写卡**，所有日志写入 `/tmp/hero4-diag.log` / `/tmp/hero4-webcam.log`，经 `h4uvc` HTTP 服务（`169.254.77.1:2324`）只读获取。
- 主机侧脚本用 `.venv`（Python 3.10）里的 `pyusb` + `libusb-package`，不依赖 Homebrew。
- 结论必须标注证据来源（哪份日志、哪次实机、哪次构建）。没有实机证据的推断要写"未验证"。
