# AI 交接文档：HERO4 Black USB 摄像头与行车控制

> **2026-12-12 阶段 1–4 全部核心需求与 `-r8` 体验加固实机验收通过：**
> 1. **阶段 1（N1）实机通过**：`build/firmware-unified-20261212/` 刷入、原厂拍照/删除、自动清理 `UPDATE/`、插卡/无卡 USB1 自动开机及统一固件上二次 TF 刷机全部通过。
> 2. **阶段 2（N2 行车记录）实机通过**：排查出原厂 RTOS 开机不初始化 `CSI 0x3d` 且录像瞬间暂停电池充电（`/status["2"]` 从 `4` 掉回 `3`），`h4dash` 改为只读 `/dev/mem` 读取 Ambarella A9 硬件 `VIC_RAW_STA_REG`（`0x60003008` bit 0，`USBVBUS_IRQ`）后，纯电池待机/手动录像、USB 自动 20 分钟循环录像（22.25s `G0110048.MP4`）、手动按停 14.66s 不抢录、拔线 3.35s 停录封包（15.64s `G0120049.MP4`）+ 2.10s 安全关机全部通过（证据：`build/logs/h4-diag-dashcam-20261212-r4-pass.log`）。
> 3. **阶段 3–4（N3 4K 摄像头 A1–A5 + `-r8` + OBS）全量实机通过**：macOS A1–A4 通过后，在 Windows 11 测试机反汇编 `usbvideo.sys`（`0x14003921c`）根除 Code 10 / Event ID 228（UVC 1.1 Processing Unit 描述符 `11 B → 12 B` 补齐 `bmVideoStandards`）；系统自带 `usbvideo.inf` 免驱启动（`Status: OK`），DirectShow 识别 `3840x2160 @29.97 bt709`，完成 **60 秒（1800 帧 / 8.00 Mbps / 0 错）、10 分钟 A5（17,985 帧 / 29.975 fps / 7.99 Mbps / 571.71 MiB / 全量解码 0 错，日志 `build/logs/win11-a5-10min-20261212.log`）以及 OBS Studio 33.0.3 4K30 NVDEC 硬件解码实景预览（29.970 fps / 0 跳帧 / 1.5–2.0% CPU，日志 `build/logs/win11-obs-33-4k-preview-20261212.log`）**；`-r8` 实测通过 **Windows 10/10 连续开关流与两轮选择性挂起（15s/20s）恢复零卡死**（日志 `build/logs/win11-reopen-10x-r8-20261212.log`）、**纯电池手动开机零干扰**、以及 **4K 模式下直接拔 USB 线 3 秒自动关机且不重醒**。

> **2026-12-11 恢复完成：** ⛔ **SD 刷机通道阻塞已彻底解除！** 已在实体 Windows 11 主机上经 USB 底层模式（`4255:0009`）+ USB 以太网（`10.9.9.1`）完成原厂 `HD4.02.03.00.00` 全 9 分区刷写与回读 SHA256 校验，验证拍照/机内删除恢复正常，并经 **TF 卡官方升级通道成功升回原厂 `v05.00.00`**。完整 USB 救砖手册与避坑经验见 [USB 底层救砖与原厂恢复实战手册](USB_RECOVERY_GUIDE.md)。

> **历史恢复交接（已完成，保留作档案）：** [Windows 原厂恢复交接指南](WINDOWS_RECOVERY_HANDOFF.md)、[11 月恢复排查与聊天交接](RECOVERY_SESSION_20261111_20261112.md)。

> 面向接手的 AI 代理或工程师。本文件只写**可验证的东西**，并把"已验证""推断""未验证"严格分开。
> 最后一轮实机操作：**2026-12-12**（阶段 1 统一固件与二次 TF 刷机、阶段 2 硬件 VBUS 行车记录与断电安全关机、阶段 3 真实 4K30 Wide H.264 抓取解码与零视频/日志写卡全部实机通过）。
> 入口文件是仓库根目录的 [`AGENTS.md`](../AGENTS.md)。

---

## 1. 一句话现状

统一 TF-安全双模式固件（`build/firmware-unified-20261212/` 与多档码率版 `build/firmware-unified-20261212-br16/`）与正式卡包（`-r9` 实机全量验收，`-r12` 为当前最新正式卡包，循环录像窗口为 5 分钟 `setting 6=1`）已于 2026-12-12 **完成全部核心目标与 OBS 实景预览验收**：阶段 1（TF 二次刷机 + USB1 自动开机）、阶段 2（硬件 VBUS 行车记录 + 断电 3s 停录安全关机）、4K A1–A5（Windows 11 原生 `usbvideo.inf` 免驱 60 秒与 10 分钟 17,985 帧零解码报错稳态）、**OBS Studio 33.0.3 4K30 NVDEC 实景预览（29.970 fps / 0 跳帧）**、以及 `-r8` Windows 10/10 开关流/挂起恢复零卡死、纯电池开机零干扰与拔线 3s 自动关机。可选后续仅剩 Linux `uvcvideo` 抽检与 2 小时耐久。

**4K 高码率与方案 1 / 方案 2 完整结论（2026-12-13）**：`h4uvc` 直连内核 Generic Netlink `"streaming"`（D21）+ 方案 2 统一固件 **`build/firmware-unified-20261213-gop30-br60/`**（`camera_firmware.bin` `a63e5845…`，`stream.bin` `a60d8fa6…`）已全部实机刷入并完成阶梯摸顶验收：
- **30 Mbps + `N=30` GOP 实机完胜**（`-r14` 诊断实测，证据 `build/logs/r14-30m-gop30-boot/` 与 `build/capture/uvc-4k-30m-gop30-r14.h264`）：相机侧 70 s `2,100` 帧稳态 `29.92–30.04 fps / 29.89–30.04 Mbps`（`dropped=0, ipc_gaps=0, enobufs=0`），USB 15 s `436/436` 帧（14/14 严格 30 帧 GOP）VideoToolbox `3840x2160` 零报错硬解；与 30M `N=15` 直接对比，第 15 帧 `528 KB` 冗余非 IDR I 帧完全消除（变为 `107 KB` P 帧），IDR 均值 `+20%`（`514→617 KB`），其余 P 帧 `+13–14%`（`~93→~105 KB`），非 IDR 峰值骤降 74%（`654.7→169.3 KB`）；
- **精准测出硬件物理排空上限 = `38.38 Mbps`（H23）**：45 Mbps 实测 300 帧（53 MB）耗时 11.70 s = **`25.64 fps / 38.38 Mbps`**（0 丢包，33 s 后积压触发 `status[43]=32` 停流），60 Mbps 约 12 s 积压停流；
- **最终生产定档（`-r15`）**：最新正式发布卡 **`build/card-unified-20261213-r15/`** 已将**默认 4K 码率设为 30 Mbps（`CSI 0x43=78`）**（`hero4-bitrate` 可选 `8/16/24/30`，超上限值自动回退 30M；使用旧 `firmware-unified-20261212` 固件需在卡根放 `hero4-bitrate=8`）；并已在 Windows 11 26H2 + OBS Studio 33.0.3 上完成带电池 22 分钟（`39,120` 帧）及**拔电池纯 USB 供电 24 分钟（`42,633` 渲染帧、`0/42,633` 跳帧、精确 `29.970 fps`、`1.21–1.92 ms` 渲染、`1.84–2.10%` CPU、DirectShow `30.00 Mbps` `421/421` 帧 0 解码错、零掉压/热断流）**实机长稳验收（日志 `build/logs/win11-obs-30m-gop30-nobat-20261213.log`）。

---

## 2. 目标与验收标准

### 2.1 目标

1. **主目标：4K USB 摄像头。** 相机原生 4K 主编码器 → 内存 TS → UVC bulk 端点，
   目标 3840×2160、30000/1001 fps（29.97，30p 档）、H.264 High profile（`-gop30-br60` + `-r15` 默认 **30 Mbps + `N=30` GOP**，可选 `8/16/24/30 Mbps`，均已实机端到端零丢包硬解；物理上限实测 `38.38 Mbps`），主机用原生 UVC + OBS 直接可选。
2. **副目标：行车记录（dashcam）。** 5 分钟循环录像（`setting 6=1`；`-r4` 阶段曾实测 20 分钟档）、断电 3 秒停录并安全关机、恢复供电则续录。
3. **共同约束：不破坏原厂可用性**，且 4K 全程不写 SD 卡。

### 2.2 4K 的验收标准（A1–A5 已全部实机通过）

| 编号 | 验收项 | 现状 |
|---|---|---|
| A1 | 相机可启动并进入 `webcam` 模式，`CSI 0x43=75 → 0x4d=13387` 武装成功且 `/tmp/hero4-4k-no-sd` 存在 | ✅ **2026-12-12 实机通过**（`http://169.254.77.1/gp/gpControl/status` 实测 `mode=0/0 res=1 fps=8 fov=0 ntsc=0 rec=0 stream_enable=1`） |
| A2 | UVC 描述符单帧 3840×2160；主机协商成功 | ✅ **2026-12-12 macOS + Windows 11 双平台实机通过**（macOS `uvc_raw_macos.py` + Win11 Build 26100 原生 `usbvideo.inf` 免驱启动 `Status: OK`，DirectShow 识别单档 `3840x2160 @29.97 bt709`） |
| A3 | 实际码流 SPS 为 3840×2160 High、PTS 递增、29.97 | ✅ **2026-12-12 macOS + Windows 11 双平台实机通过**（macOS 300/300 硬解；Win11 DirectShow 60s 实抓 1800 帧 `29.96 fps / 8.00 Mbps`，全量解码 0 报错，抽帧 `g4_win_frame.jpg` 目视清晰） |
| A4 | 全程零 SD 写命令（卡上不出现任何新文件） | ✅ **4K 会话文件级通过（2026-12-12）**（`sd-before/after-4k-20261212.txt` 实测零 `h4-diag.log`、零新视频、`MISC/version.txt` 哈希不变；仅开机武装前原厂挂载刷新了 5 KB `mdb.db` 索引；未接外部 SD 总线逻辑分析仪） |
| A5 | 连续运行 10 分钟无丢帧累积、无内存耗尽 | ✅ **2026-12-12 Windows 11 实机通过**（`build/logs/win11-a5-10min-20261212.log`：连续 600s 抓取 **17,985 帧 = 29.975 fps**、`599,479,412 B`（`571.71 MiB / 7.99 Mbps`）、`599` 完整 GOP，17,956 帧全量解码 **0 报错**，全程无丢帧、无热降频、无掉线） |

---

## 3. 硬约束（不可协商）

1. **4K 不写卡。** 不接受"边录卡边转发"，也不接受任何写卡兜底路径（4K 诊断日志亦仅写 `/tmp/hero4-diag.log`）。
2. 4K 模式必须先经 `CSI 0x43=75` 武装 RTOS 并读回确认 `CSI 0x4d=13387`（fail-closed），武装后锁存至重启，强制拒绝全部 5 个 RTOS SD 写/擦除入口及录像入口；但**开机默认态保持原厂读写**，确保 TF 卡刷机与 `dashcam` 不被破坏。
3. 4K 与 `dashcam` 在同一次开机周期内互斥：一旦进入 4K 武装（`/tmp/hero4-4k-no-sd` 存在），`h4.sh` 拒绝 `dashcam`（需重启复位 `g_4k_mode=0`）。
4. 不引入麦克风、root shell、内部安装、远程管理服务。
5. 固件补丁只改 RTOS（`section_1`）与 RootFS 挂载脚本（`section_4`），**不改 loader、kernel、DSP、ROMFS 镜像**。

---

## 4. 系统三层结构

```
┌─ 主机（macOS 本机 / 目标 Windows+OBS）───────────────────────────┐
│  scripts/uvc_raw_macos.py   用户态 UVC 状态机（probe/commit/bulk）│
│  scripts/usb_watch_macos.py USB 枚举时间线                        │
│  scripts/fetch_camera_log_macos.py  经 USB 以太网取日志           │
└───────────────────┬──────────────────────────────────────────────┘
                    │ USB 2.0 high-speed，复合设备 1d6b:0104
┌───────────────────┴──────────────────────────────────────────────┐
│ 相机 Linux 侧（Armbian 3.8.0 PREEMPT / ARMv7）                     │
│  h4.sh（SD 挂载钩子，见 UPDATE/ 即避让）→ 模式分派 → webcam.sh / h4dash │
│  webcam.sh: h4csi wait 30 → CSI 0x43=75 武装 + 0x4d=13387 ACK →        │
│             h4dash --prepare-webcam → insmod 7 模块 → ifconfig usb0 →   │
│             /dev/video0 → h4uvc --4k -p 常驻（失败 2 秒后重来）         │
│  h4cam.ko: UVC gadget 描述符 + 取流；h4uvc: 预设、喂流、4K 校验、日志服务 │
│  ambarella_udc_h4.ko: 打过补丁的 UDC 驱动（悬起/恢复/EP0 追踪）     │
└───────────────────┬──────────────────────────────────────────────┘
                    │ gpStream / gpNet / CSI
┌───────────────────┴──────────────────────────────────────────────┐
│ RTOS（Ambarella A9，固件 camera_firmware.bin）                     │
│  原厂预览编码器（副）、4K 主编码器、USB 模式控制、SD 驱动           │
└──────────────────────────────────────────────────────────────────┘
```

**USB 复合设备描述符（2026-10-19 实测解析）**

| 接口 | 类 | 端点 |
|---|---|---|
| 0 | CDC ECM 控制（02/06） | `ep82` 中断 16 |
| 1 alt 0 / alt 1 | CDC Data（0a/00） | alt1: `ep81` IN bulk 512、`ep01` OUT bulk 512 |
| 2 | UVC VC（0e/01） | `ep83` 中断 16 |
| 3 alt 0 | UVC VS（0e/02） | `ep85` bulk 512（bulk 只有一个 alt） |

UVC：1 个格式 `frame-based`，GUID `H264`（`4832363400001000800000aa00389b71`），
frame 1 = 1920×1080 @29.97，frame 2 = 1280×720 @29.97。**这两档与实际发出的码流不符**，见 5.3。

---

## 5. 已验证的事实

每条都注明证据。`docs/HARDWARE_DEBUG.md` 有完整的逐轮时间线与原始日志片段。

### 5.1 相机平台

| 事实 | 证据 |
|---|---|
| Linux 3.8.0 PREEMPT、ARMv7、gcc 4.7.3 | `docs/HARDWARE_DEBUG.md` §3 |
| SD 挂载点 `/tmp/fuse_d`（ambafs, rw）；`/tmp` 为 tmpfs rw | 同上 |
| Linux 从**休眠镜像恢复**：`/proc/uptime` 跨"关机"延续，进程表也延续 | 同上（不能再用 uptime 判重启） |
| 无 `mktemp`、无 `timeout`；有 sh/insmod/h4csi 所需的最小工具集 | 同上 |
| 原厂 USB 身份 `2672:000e`（PTP）；自定义服务生效后为 `1d6b:0104` | 实机 `ioreg` |

### 5.2 启动与模式分派

| 事实 | 证据 |
|---|---|
| 原厂 mount 钩子被替换为 `[ -f $2/h4.sh ] && sh $2/h4.sh &`，同一个挂载可能**触发两次** | 实机日志（两次间隔 15 秒） |
| `h4.sh` 用 `/tmp/hero4-mode.lock` 做单实例；锁内写 pid，持有者已死则接管 | `sdcard/h4.sh` |
| 挂载瞬间调用 `h4csi set 0x43 1` 会 `gpMbox_txopen ENOENT` → assert → **整个进程组消失** | 2026-10-17 轮次 6、2026-10-18、2026-10-19 各一次 |
| `h4csi`/`h4dash` 现已通过 `mq_open("/to_gpnet", O_WRONLY \| O_NONBLOCK)` 前置探活；`webcam.sh` 先 `h4csi wait 30` 再发 `CSI 0x43=75` 武装 4K 并轮询确认 `CSI 0x4d=13387` | `src/h4csi/h4csi.c`、`sdcard/h4/webcam.sh`（2026-12-12 实机通过） |

### 5.3 UVC 链路（全部实机通过）

| 事实 | 证据 |
|---|---|
| 枚举成功：`config #1: Camera + Ethernet`、`uvc_function_set_alt(2,0)(3,0)`、UDC `Configured`、high-speed | 2026-10-17 轮次 6 日志 |
| 枚举前提：**插线那一刻相机不在自己的 USB 模式**（`/status` 的 43 == 0） | 2026-10-17 轮次 6 |
| Windows 主机上枚举后约 2 秒 RTOS 切回自己的 USB 模式（43 = 7），链路落 `Bussuspend` | 2026-10-17 轮次 6 |
| 加上 `sleep_guard`（预设前后重设 `0x43`）后，macOS 上 `Configured` 稳定约 500 秒，`0x43` 读数始终 `01 00 00 00`，`up`/`t` 增量一致（Linux 从未被挂起） | 2026-10-19 相机日志 |
| **取流成功**：`SET_CUR(PROBE)` → `GET_CUR` → `SET_CUR(COMMIT)` → `ep85` bulk，10 秒 703 包 / 约 252 帧 / 9.62 MB / 8.04 Mbps | `build/capture/stream-root.log`、`build/capture/uvc-1080p.h264` |
| 实际码流：**848×480、Main profile、level 3.0、约 25 fps、8.04 Mbps**，约每 8 帧一个 IDR+SPS+PPS，252 帧 1 处解码错误 | ffprobe + 解码 + NAL 统计 |
| 848×480 是**副编码器**（与 `.LRV` 同一个）在 1080 档的原生尺寸；1080p 以上只存在于主编码器 | 上游 `upstream/hero4-webcam/docs/findings.md` + 本次实测吻合 |
| 25 fps 来自 fps 档位（启动 `video 8/9/0`，档 9）；30 fps 档是 `08 08 00` | 上游记录 + 启动日志 |
| macOS 的 AVFoundation **不暴露** frame-based H.264，只给未压缩格式 → ffmpeg 打开设备会永久阻塞；必须用用户态 UVC 驱动 | 2026-10-19 实测（整份日志 0 条 UVC 类请求） |
| macOS 上 VS 接口归 `UVCAssistant.systemextension`；非 root `claim`/`seize` 均 `Access denied`，**root 下 seize 成功** | 2026-10-19 实测 |

### 5.4 驱动与工具现状（2026-12-12 统一双模式构建）

| 项 | 当前值 |
|---|---|
| `build/modules/ambarella_udc_h4.ko` | `d703a41c…`（EP0 setup 逐包追踪、悬起前核对 `USB_DEV_SUSP_STS`、未命名中断 `0x4` 撤销锁存并 `driver->resume`、队列被拒按端点打印） |
| `build/modules/h4cam.ko` | `5a326dc7…`（`fourk=1` 单帧 3840×2160p29.97 8 Mbps 描述符） |
| `build/tools/h4csi` | `e868b31a…`（新增 `/to_gpnet` 非阻塞 `mq_open` 探活与 `ready`/`wait` 子命令，避免 `libcsi.so` 断言崩溃） |
| `build/tools/h4dash` | `8e94e9ee…`（修复 HTTP `200 {}` JSON 校验、`/to_gpnet` 探活、`0x43=1` 保活、USB 模式退出、手动电池开机防误关机、`/status` 回读校验） |
| `build/tools/h4uvc` | `a5fef021…`（修复 `--4k` HTTP `200 {}` JSON 校验、增加 4K `/status` 回读校验与 `CSI 0x4d=13387` 双重确认、16 KiB HTTP 缓冲、`:2324` 只读日志服务） |
| `build/rtos4k/stream.bin` | `e6c4f1a6…`（1,308 B，链接至隔离 `test_btree` 槽位 `0x03a1c6a8..0x03a1cea0`，运行时门控双模式 payload） |
| `build/firmware-unified-20261212/` | `camera_firmware.bin` SHA256 `372a6d51…`（`hardware_validation: NOT_RUN`） |
| 离线校验 | `verify_build.py`（0 缺失符号 / 0 vermagic 错 / 0 未解析用户符号）+ `run_checks.sh`（22 项 Python 单测 + 3 项 ASan/UBSan C 单测 + `uvc_control_test` 全绿） |

---

## 6. 历史阻塞（已于 2026-12-11 解除）：SD 刷机通道

> **最新结论（2026-12-11 实机闭环）：已彻底解决！** 完整步骤、实测日志、六大避坑经验与复现命令见 [`docs/USB_RECOVERY_GUIDE.md`](USB_RECOVERY_GUIDE.md)。
>
> - 通过实体 Windows 11 主板后置 USB 口 + 系统自带 WinUSB 驱动打通 `4255:0009`（`14,184 xfers/s`），启动只读 RAM Linux 读出真实 NAND 布局（Micron 512 MiB，固件区 0 坏块，`Calibration Data` 位于 `0x1ef20000`–`0x1ffc0000`）与在片 PTB（确认仅 `PRI`/`RFS` 偏离原厂 v05.00.00）。
> - 使用自建已审计 USB 以太网恢复环境（绕开故障 TF 卡、无 telnet/root shell、内核强制 `mtd1` 只读、擦前备份 17 MiB `mtd1-calibration.bin`、擦前后全 9 分区 SHA256 核验），2 分 37 秒刷回原厂 `HD4.02.03.00.00`。
> - 重启实测 3 张照片落盘有效（原机序列号 `C3121125406903` 与 Wi-Fi MAC `d4d9198e7576` 完好保留）、机内删除清空 `DCIM/`、**随后经 TF 卡顺利官方升回原厂 `v05.00.00`**。

以下 6.1–6.3 保留 2026-10-20 排查历史作参照：

### 6.1 现象

四个包在同一台相机上**全部**"开机立刻提示「摄像机更新失败」"，**没有进入箭头闪烁流程**——
说明是校验/解析阶段即被拒，而不是写到一半失败。

| 包 | 改动区间数 | SD 写门 | 结果 |
|---|---|---|---|
| `firmware-usb-wake` | 27 | 无 | 2026-10-16 **刷入成功**；2026-10-20 重刷 ❌ 立刻失败 |
| `firmware-no-sd-write` | 32 | 有（5 处） | ❌ 立刻失败 |
| `firmware-webcam-4k` | 351 | 有 + 4K payload | ❌ 立刻失败 |
| `firmware-stock-restore` | 原厂完整镜像 | — | ❌ 立刻失败 |

### 6.2 已排除的原因（都做过实测，不必重复）

| 假设 | 排除方式 |
|---|---|
| 包不完整 / 传输损坏 | 刷前逐文件 SHA256 与 `patch-manifest.json` 3/3 一致 |
| 镜像结构 CRC 未更新 | 独立复算 5 个分区 CRC + 全局 CRC，全部自洽 |
| 版本号不符 | stock 与两个补丁镜像都含 `HD4.02.05.00.00`，完全一致 |
| `UPDATE/` 里的 macOS `._*` 附加文件 | `dot_clean` 清干净后仍立刻失败 |
| 卡空间不足 | 清空废纸篓后 7.3 GiB 可用，写入 67 MB 正常 |
| 我们的钩子删掉了更新入口 | 原厂 `sd_script.sh` 只做 mount/umount，不含 UPDATE 逻辑 |
| 变砖 | 相机仍可正常开机、进入相机界面 |

### 6.3 仍成立的两个方向

- **A. 卡的文件系统有隐性损坏。** 这张卡被反复写入/删除、清空废纸篓、多次中断复制。FAT32 目录结构或
  MBR 有问题时，更新器可能在解析阶段直接放弃。**低成本、可先做。**
- **B. 相机侧更新入口在"补丁固件"状态下失效。** 唯一成功的一次是"原厂 → 补丁"；此后全部是"补丁 → 任意包"。
  但 `firmware-stock-restore` 也被拒，说明即使目标镜像与原厂一致，只要**发起方**是补丁固件就失败——
  这与"入口被补丁破坏"一致。**代价高，需要 USB 级恢复。**

> **2026-12-12 勘误（推翻旧推断）**：原 6.3 节推断「相机当前运行的是 `usb-wake` 固件」已被在片 PTB 证据推翻！2026-12-11 恢复前导出的 `data-000.bin` 分区 CRC32 为 `PRI=0xf9b24f44 / RFS=0xea1f7e7e`，与旧版 `--webcam-4k` 100% 吻合（`usb-wake` 为 `PRI=0x6b14e294 / RFS=0x6f3aeb85`）。详见 [`TF_UPDATE_FAILURE_ROOT_CAUSE.md`](TF_UPDATE_FAILURE_ROOT_CAUSE.md)。

---

## 7. 下一步（实机验证顺序）

> 相机当前处于干净原厂 `v05.00.00`，且已有 3 分钟级无卡 USB 底层兜底方案（[`USB_RECOVERY_GUIDE.md`](USB_RECOVERY_GUIDE.md)）。
> 新生成的统一固件 `build/firmware-unified-20261212/` 与卡包 `build/card-unified-20261212/`、`build/card-diag-unified-20261212/` 已完成全部离线校验（**均未实机运行**）。

### N1 刷入统一双模式固件并验证 TF 卡刷机通道依然完好（最关键）

1. 将 `build/firmware-unified-20261212/UPDATE/` 拷入 TF 卡，清理 `dot_clean -m /Volumes/<VOL>/UPDATE`，刷前逐文件核对 SHA256 与 `patch-manifest.json`（3/3 必须一致）。
2. 刷机完成后，不放 `hero4-mode` 先验证原厂拍照/机内删除正常，**并再放一次原厂 `v05.00.00` 或同一 `UPDATE/` 验证 TF 卡刷机通道不再被锁死**。
3. 验证带电池关机后插 USB 通电能自动开机（USB1 正常开机）。

### N2 验证需求 1：行车记录仪模式（`hero4-mode=dashcam`）

1. 将 `build/card-diag-unified-20261212/` 的 `h4.sh` 与 `h4/` 拷到卡根，写入精确内容 `dashcam\n` 到 `hero4-mode`。
2. 电池开机（不插 USB）：确认保持待机、不会 5 秒后误关机。
3. 关机后插 USB 电源（装电池）：确认自动开机 → 自动进入 5 分钟循环录像（`mode=0/3`，`setting 6=1`）→ 拔 USB 后 3 秒停录、等待落盘空闲 2 秒后自动关机，检查卡上 MP4 与 `h4-diag.log`。

### N3 验证需求 2：4K USB 摄像头模式（`hero4-mode=webcam`，全程不写卡）

1. 将卡根 `hero4-mode` 改为精确内容 `webcam\n`（先记录卡根目录文件列表与校验和作零写卡基线）。
2. 插 USB 接电脑（或开机后直连主机口）：确认无卡根 `h4-diag.log` 生成；通过 `fetch_camera_log_macos.py --host 169.254.77.1 --all` 拉取 `/diag`、`/log`、`/udc`，核对 `CSI 0x43=75` 武装与 `CSI 0x4d=13387` ACK 及 `4K preset readback: mode=0 ntsc=0 res=1 fps=8 fov=0`。
3. 运行 `uvc_raw_macos.py info` 核对单帧 3840×2160 描述符，再运行 `sudo .venv/bin/python scripts/uvc_raw_macos.py stream --seconds 10 --out build/capture/uvc-4k.h264` + `ffprobe` 逐项验收 A1–A5，并核对拔卡后 SD 卡无任何新增或修改文件。

---

## 8. 关键机制速查（踩过的坑）

| 机制 | 要点 |
|---|---|
| `CSI 0x43` / `0x4d` | `0x43` = `CSI_PREVENT_RTOS_DEEP_SLEEP`（抑制 RTOS 挂起，须在每次模式切换前后重设；调用前经 `mq_open("/to_gpnet")` 安全探活）。统一固件下写入 `0x43=75` (`0x4b`；`-br16` 固件起 `75/76/77/78` 分别对应 8/16/24/30 Mbps，默认仍为 `75` = 8 Mbps) 触发 RTOS 武装 4K 零写卡模式并回发 `0x4d=13387` (`0x344b`) ACK，锁存至重启。 |
| 枚举前提 | 插线瞬间 `/status` 的 43 必须为 0。开机预设负责把它清掉；如果插线时是 7，端口不会被交出来。 |
| `Bussuspend` | 致命状态。`ambarella_udc_queue()` 在 `USB_DEV_SUSP_STS` 置位时对所有请求返回 `-ESHUTDOWN`，URB 提交不进去，主机看到"枚举了但不再应答"。 |
| 取流触发 | UVC 只在主机应用发 `probe`/`commit` 后才取流。macOS 的 AVFoundation 对 frame-based H.264 不发起协商，所以必须用 `scripts/uvc_raw_macos.py`。 |
| 相机侧日志 | 默认写 `/tmp`（掉电即失）。诊断卡写卡根 `h4-diag.log`；4K 固件下写 `/tmp/hero4-diag.log` 并由 `h4uvc` 在 `169.254.77.1:2324` 提供 `/diag`、`/log`、`/udc`。 |
| 日志标记 | `S..` 脚本步骤、`W..` webcam 启动、`T..` 周期采样（含 `up=`/`t=`）、`h4udc: setup …` 主机控制请求。 |
| 休眠镜像 | Linux 从快照恢复，`/proc/uptime` 与 PID 跨"关机"延续。**判重启只看本次日志是否从 `S01` 开始。** |

---

## 9. 环境

| 项 | 值 |
|---|---|
| 开发机 | macOS（Apple Silicon），本地克隆仓库根目录 |
| Python | `.venv` 内 3.10.11；`pyusb` + `libusb-package`（自带 dylib，不需要 Homebrew） |
| 构建容器 | Docker 镜像 `hero4-build`；内核树卷 `hero4-rea-linux`；内核提交 `f30fd5b`；`--platform linux/amd64` |
| 相机 | HERO4 Black、HD4.02、原厂 v05.00.00（2026-12-11 USB 恢复后经 TF 卡升回的干净原厂态） |
| 目标主机 | Windows + OBS（原生 UVC）；Linux 亦可 |

---

## 10. 阅读顺序建议

1. `AGENTS.md`（约束与红线）
2. 本文件（目标、状态、阻塞、下一步）
3. `docs/PROJECT_MAP.md`（代码在哪儿，哪个产物是过期的）
4. `docs/BUILD_AND_VERIFY.md`（动手前先能构建、能自检）
5. `docs/DECISIONS_AND_DEAD_ENDS.md`（不要重复走过的死路）
6. `docs/HARDWARE_DEBUG.md`（需要原始时间线与日志片段时）

---

## 11. 交接约定

- **区分证据等级**：实机日志/反汇编 > 上游记录 > 推断。写结论时注明是哪一级。
- **不要写"应该可以"**：本项目的坑几乎全在"看起来应该可以"的地方（见 `DECISIONS_AND_DEAD_ENDS.md`）。
- **一次只改一个变量**，尤其是固件侧。往返成本高，混改会丢掉判读能力。
- **不要删除 `build/logs/`、`build/capture/` 里的历史证据**。
- 提交信息写"为什么"，不要只写"改了什么"——本仓库的提交历史是决策档案的一部分。
