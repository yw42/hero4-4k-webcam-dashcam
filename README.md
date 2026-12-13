# GoPro HERO4 Black — 行车记录仪与 4K30 零写卡免驱 USB 摄像头改造

> **语言 / Language**：简体中文 | [English](README_EN.md)
> **交互式项目介绍页**：[docs/showcase.html](docs/showcase.html)（在线预览：[yw42.github.io/hero4-4k-webcam-dashcam](https://yw42.github.io/hero4-4k-webcam-dashcam/)）

基于对 **GoPro HERO4 Black（HD4.02，原厂固件 `v05.00.00`）** 的 Ambarella A9 双核（RTOS + Linux 3.8）逆向分析与固件改造，使用**同一套 TF 刷机安全固件** + 自研内核/用户态 UVC 套件，实现两种可随时切换的工作模式：

1. **行车记录仪模式（`hero4-mode=dashcam`）**：USB 通电自动开机 → 自动开启原生 **5 分钟循环录像** → 拔线/熄火持续 ≥3 秒自动停录封包并安全关机；纯电池手动开机零干扰，尊重手动按停。
2. **4K30 零写卡免驱摄像头模式（`hero4-mode=webcam`）**：USB 通电自动开机 → 运行时动态武装 4K30 Wide 主编码器（`3840×2160 @ 29.97 fps`，H.264，**默认 30 Mbps + `N=30` 单 I 帧 GOP**）→ 经内核 Generic Netlink 直连至 UVC 1.1 bulk，**全程零 SD 写入**；Windows 11 系统自带 `usbvideo.inf` 免驱即插即用（OBS 硬件解码实测 29.970 fps / 0 跳帧），直接拔 USB 线 3 秒安全关机。

> [!WARNING]
> **免责声明与版权说明**
> - 本项目为非官方逆向与开源实验工程，与 GoPro, Inc. 无任何隶属关系；`GoPro` 与 `HERO4` 为 GoPro, Inc. 注册商标。
> - 刷写自定义固件存在设备变砖风险，操作前请务必阅读 [TF 刷机安全说明](docs/TF_UPDATE_FAILURE_ROOT_CAUSE.md) 与 [USB 底层救砖手册](docs/USB_RECOVERY_GUIDE.md)，风险由使用者自行承担。
> - **本仓库及 Releases 不包含、不分发任何 GoPro 原厂或补丁后的专有固件二进制**。使用者须自行准备官方 `HD4.02 v05.00.00` 的 `UPDATE.zip`，在本地通过本仓库脚本构建与打补丁。

---

## 核心特性与实机验证状态

| 模块 | 能力与实机验证结论（HERO4 Black HD4.02，原厂 `v05.00.00`） |
|---|---|
| **统一 TF-安全双模式固件** | ✅ USB1 来电自动开机（插卡/无卡均验证）；默认启动态保持 100% 原厂 SD 读写能力，**完整保留后续 TF 卡升级与回滚原厂固件能力**（已实测二次 TF 卡刷机通过）；检测到 `UPDATE/` 目录自动跳过自定义服务 |
| **行车记录仪（`dashcam`）** | ✅ 通过只读 `/dev/mem` 读取 Ambarella A9 硬件 VBUS 寄存器（`VIC_RAW_STA_REG` `0x60003008` bit 0），解决原厂录像暂停充电导致状态误判问题；实测纯电池待机/手动录像零干扰、USB 自动开录、手动按停不抢录、断电 3 秒停录封包 + 空闲 2 秒安全关机全部通过 |
| **4K30 免驱摄像头（`webcam`）** | ✅ 运行时按 `CSI 0x43=75 → 0x4d=13387` 精确握手锁存本次开机周期的 RTOS 禁写门控（5 个 SD 写/擦除入口与录卡入口均 fail-closed），4K 主编码器直出 UVC 1.1 bulk，**零视频/零日志写卡**（诊断日志仅驻留 `/tmp` 并经 `169.254.77.1:2324` 只读访问） |
| **Windows 11 + OBS 实机验收** | ✅ 修复 UVC 1.1 Processing Unit 描述符（12 B 补齐 `bmVideoStandards`）与 `ambarella_udc` bulk 重开卡死后：Windows 11 自带 `usbvideo.inf` 免驱枚举 `Status: OK`；**30 Mbps `N=30` 无电池纯 USB 供电 OBS Studio 33.0.3 24 分钟长稳实测：42,633 帧 / 精确 29.970 fps / 0 跳帧 / 1.21–1.92 ms 渲染 / 1.84–2.10% CPU / DirectShow 30.00 Mbps 零解码错**（另有带电池 22 分钟 39,120 帧与 8 Mbps 10 分钟 17,985 帧）；**10/10 连续开关流 + 选择性挂起恢复零卡死**；纯电池开机零干扰、拔线 3 秒安全关机 |
| **macOS 实机验收** | ✅ 实测 `1d6b:0104` 单档 `3840×2160 @ 29.97 fps` 协商、300/300 帧 VideoToolbox 硬解零报错、4K 会话前后 SD 卡零写入比对通过 |
| **无卡 USB 底层救砖** | ✅ 已在实体 Windows 11 主机经 Ambarella USB 底层模式（`4255:0009`）+ USB 以太网完成全 9 分区擦写与 SHA256 回读核验，约 3 分钟可恢复原厂系统（见 [docs/USB_RECOVERY_GUIDE.md](docs/USB_RECOVERY_GUIDE.md)） |

> **关于 4K 码率优化、GOP 调优与硬件上限**：此前 A/B 实测原厂 Linux 用户态中转进程 `gpStream`（`libgpipc.so` 硬编码 128 KiB Netlink 缓冲 + 每 513 包同步 `system()` 写 `/dev/kmsg`）吞吐上限仅为 **~9.0–9.5 Mbps**。现新版 `h4uvc` **直连内核 Generic Netlink `"streaming"`**（8 MiB 有效 `SO_RCVBUF`，彻底绕过 `gpStream` 与 UDP 环回，保留 `--gpstream` 回退），配合新版统一固件（`-gop30-br60`）在武装时将 4K30 GOP `N` 由 `15` 调为 `30`（彻底消除第 15 帧 528 KB 冗余非 IDR I 帧，同等 30 Mbps 下 IDR `+20%`、P 帧 `+13–14%`）。实机阶梯测试精准测出单核 ARM Linux 3.8 + RPMSG 端到端排空上限为 **`38.38 Mbps`**（45M/60M 会触发积压停流，见 H23）；**`30 Mbps + N=30`** 留有 ~22% CPU/IPC 安全余量，70 s 相机侧零丢包、USB 端到端 436/436 完整帧 VideoToolbox `3840×2160` 零报错硬解，现已作为 **`-r15` 默认档位（`CSI 0x43=78`）**（卡根可选 `hero4-bitrate` 覆盖为 `8`/`16`/`24`/`30`；旧版 `firmware-unified-20261212` 固件需设为 `8`），详见 [docs/DECISIONS_AND_DEAD_ENDS.md](docs/DECISIONS_AND_DEAD_ENDS.md)。

---

## 环境要求

- **目标相机**：GoPro HERO4 Black（`HD4.02`），需自行准备官方 **`v05.00.00`** 固件包 `UPDATE.zip`。
- **构建主机**：macOS 或 Linux，需安装：
  - Python 3.10+
  - Docker（用于运行 `hero4-build` Linux/ARM GCC 4.7.3 交叉编译镜像与 Linux 3.8 内核树，Apple Silicon 自动以 `--platform linux/amd64` 运行）
  - 宿主机 C 编译器（`cc` / `clang` / `gcc`，用于运行 C 单测）

---

## 快速开始

### 1. 准备 Python 环境与原厂固件

```sh
python3 -m venv .venv
.venv/bin/pip install -r requirements.txt

# 将官方 HERO4 Black v05.00.00 的 UPDATE.zip 解包至本地 firmware/（该目录已 gitignore）
.venv/bin/python scripts/prepare_firmware.py /path/to/UPDATE.zip
```

### 2. 编译内核模块、相机工具与 RTOS 4K 载荷

```sh
bash scripts/build_all.sh
```

该步骤会在 Docker 专用卷中构建所有 ARM 运行时产物（`ambarella_udc_h4.ko`、`h4_udc_dev.ko`、`h4cam.ko`、`h4csi`、`h4dash`、`h4uvc` 及 RTOS 双模式载荷），并生成 `build/module-check.json`（核验内核导出符号、`vermagic` 与 glibc ABI）。

### 3. 生成统一固件补丁包、运行自检并组装 SD 卡

```sh
# 1) 生成统一 TF-安全双模式固件更新包（精确校验原厂三成员 SHA256 与分区 CRC）
.venv/bin/python scripts/patch_firmware.py /path/to/UPDATE.zip build/firmware-unified

# 2) 运行全套离线自检（C ASan/UBSan + Python 单测 + Shell 语法 + 符号/ABI 核验）
bash scripts/run_checks.sh /path/to/UPDATE.zip

# 3) 组装发布版 SD 卡运行目录（不含 UPDATE/ 与激活配置）
.venv/bin/python scripts/assemble_card.py build/card-unified
```

### 4. 刷入固件与启用模式

1. **核对校验和**：刷机前务必核对 `build/firmware-unified/UPDATE/` 下三个文件的 SHA256 与 `patch-manifest.json` 完全一致。macOS 复制到 TF 卡后请在终端执行 `dot_clean -m /Volumes/<卷名>/UPDATE` 清理 `._*` 隐藏文件。
2. **刷入统一固件**：将 `build/firmware-unified/UPDATE` 文件夹复制到 FAT32/exFAT TF 卡根目录，插卡开机等待刷机与自动重启完成（相机成功刷机后会自动删除 `UPDATE/`）。
3. **部署运行文件**：将 `build/card-unified/` 中的内容复制到 TF 卡根目录。
4. **选择工作模式**：在 TF 卡根目录创建名为 **`hero4-mode`** 的纯文本文件，内容严格为以下二选一（**严禁 CRLF、空格或 UTF-8 BOM**，可直接复制 `examples/hero4-mode.dashcam` 或 `examples/hero4-mode.webcam`）：
   - `dashcam`：启用行车记录仪模式
   - `webcam`：启用 4K30 零写卡免驱 USB 摄像头模式
5. **停用或恢复原厂**：
   - 删除卡根 `hero4-mode` 即可停止自定义服务（USB1 来电自动开机由固件提供，不会随删除配置关闭）。
   - 如需完全还原原厂行为，将官方原厂 `v05.00.00` 的 `UPDATE/` 放回卡根正常 TF 刷机即可。

---

## 已知限制与注意事项

- **循环录像容量规则**：`dashcam` 复用原厂 5 分钟循环覆盖规则（`setting 6=1`），仅滚动覆盖当前循环会话，不会自动删除卡上其他历史文件。
- **无麦克风与无远程 Shell**：项目主动移除了音频/AAC 采集、网络 root shell 与内部安装逻辑，仅保留视频流与必要的本地控制接口。
- **USB 身份与接口**：沿用上游 `1d6b:0104` 复合设备（含 CDC ECM `usb0` 与 UVC 1.1），仅作个人/实验用途，不作为商业设备稳定 VID/PID 承诺。
- **Linux `uvcvideo` 与长时热稳**：macOS 与 Windows 11（含 10 分钟 A5 与 OBS 实景）已全量实机通过；Linux 6.x `uvcvideo` 抽检与 2 小时以上长时热稳耐久验证欢迎社区补充反馈。

---

## 仓库结构与文档导航

| 目录 / 文档 | 说明 |
|---|---|
| `src/h4cam/`, `src/ambarella_udc/`, `src/h4_udc_dev/` | 相机侧 Linux 3.8 UVC 1.1 驱动与修复后的 Ambarella UDC 驱动 |
| `src/h4uvc/`, `src/h4dash/`, `src/h4csi/` | 相机侧 4K TS→UVC 转发器、硬件 VBUS 行车状态机、CSI 控制工具 |
| `src/rtos4k/` | Ambarella RTOS 侧 4K30 主码流路由与运行时禁写门控 ARM 载荷 |
| `scripts/` | 固件解包/打补丁、Docker 交叉编译、符号核验、组卡、主机 UVC 抓取与救砖脚本 |
| `sdcard/`, `sdcard-diag/` | 相机 TF 卡发布版与诊断版启动脚本 |
| `tests/` | C（ASan/UBSan）状态机/UVC/RTOS 单测与 Python 固件/派发/救砖单测 |
| [docs/BUILD_AND_VERIFY.md](docs/BUILD_AND_VERIFY.md) | 完整构建、校验、组卡与打包流程 |
| [docs/TF_UPDATE_FAILURE_ROOT_CAUSE.md](docs/TF_UPDATE_FAILURE_ROOT_CAUSE.md) | 旧版禁写方案锁死 TF 刷机的根因报告与统一双模式架构设计 |
| [docs/USB_RECOVERY_GUIDE.md](docs/USB_RECOVERY_GUIDE.md) | 无卡 USB 底层救砖与原厂恢复实战手册 |
| [docs/REVERSE_ENGINEERING.md](docs/REVERSE_ENGINEERING.md) | 固件逆向证据、地址偏移与调用路径 |
| [docs/4K30_INVESTIGATION.md](docs/4K30_INVESTIGATION.md) | 4K30 主码流零写卡技术方案与边界 |
| [docs/DECISIONS_AND_DEAD_ENDS.md](docs/DECISIONS_AND_DEAD_ENDS.md) | 关键架构决策与已证伪的路线记录 |
| [docs/HARDWARE_DEBUG.md](docs/HARDWARE_DEBUG.md) / [docs/TEST_RESULTS.md](docs/TEST_RESULTS.md) | 实机调试日志与各阶段验收记录 |
| [docs/PROVENANCE.md](docs/PROVENANCE.md) | 上游来源、修改范围与 GPL-2.0 合规说明 |

---

## 致谢与许可证

- 相机侧 UVC/UDC/工具链框架衍生自 Victor Torres 的 GPL-2.0 项目 [victor-torres/hero4-webcam](https://github.com/victor-torres/hero4-webcam)（commit `e6d150e89ec5a069451604de5a699010dccc0b67`）。
- 相机 Linux 3.8 内核源码基于 [evilwombat/linux-hero4](https://github.com/evilwombat/linux-hero4)（commit `f30fd5bf6d6c003e8d46836aa0747b22e27497e2`）。
- 本项目遵循 **GNU General Public License v2.0（GPL-2.0）** 开源，详见 [LICENSE](LICENSE) 与 [docs/PROVENANCE.md](docs/PROVENANCE.md)。
