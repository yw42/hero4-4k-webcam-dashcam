# 关键决策与被证伪的假设

> 这份文档的目的是**避免重复劳动**。本项目的坑几乎都藏在"看起来应该可以"的地方，
> 下面每一条"已证伪"都对应一次实机或离线实测，附证据位置。
> 状态与下一步见 [`AI_HANDOFF.md`](AI_HANDOFF.md)。

---

## 1. 设计决策

| 编号 | 决策 | 理由 | 代价 / 后果 |
|---|---|---|---|
| D1 | 用**自写 UVC gadget**（`1d6b:0104`）取代原厂 PTP（`2672:000e`） | 原厂 USB 模式只提供 PTP/MTP，无法免驱出视频；UVC gadget 需要 Linux 侧接管 UDC | 必须替换 UDC 驱动并关闭原厂 USB 模式；身份变了，原厂软件不再识别 |
| D2 | 复合设备里**保留 CDC ECM**（`usb0`，`169.254.77.1`） | 维持上游的 UVC 接口编号，避免描述符重排；同时白送一条不写卡的日志通道 | 主机侧多绑一个网卡（macOS 实测会主动发 147 个包） |
| D3 | `webcam` 模式复用**原厂预览（副）编码器** | 副编码器已有完整的启动路径与生命周期，风险最低 | 实际输出受副编码器限制：1080 档只有 **848×480**。想要 720p 要改固件 idle 表，想要更高只能走主编码器 |
| D4 | 4K 走**主编码器 → 内存 TS → UVC**，不复用预览 | 主编码器是唯一能出 4K 的路径 | 需要注入 RTOS payload（`src/rtos4k/`）、新的时间状态初始化、以及不写卡保护 |
| D5 | `0x43` **不在挂载瞬间调用**，且所有 `libcsi.so` 调用前先做 `/to_gpnet` 非阻塞探活 | 挂载瞬间 gpNet 邮箱常未就绪，`libcsi.so` `gpMbox_txopen` assert 会带走整个进程组 | `h4csi` 与 `h4dash` 现链接 `librt.so.1` 先行 `mq_open("/to_gpnet", O_WRONLY \| O_NONBLOCK)`；`webcam.sh` 先 `h4csi wait 30` 再武装，`h4uvc` 每次模式切换前后重设 |
| D6 | 发布脚本**去掉 `set -e`**、去掉 `$!`/`wait`/`$(( ))` | 相机 sh 很老：`set -e` 会掩盖首个失败的 insmod；后台+看门狗+wait 的组合在相机上会莫名退出 | 脚本变长，必须每步写编号标记（`S..`/`W..`/`T..`）才能定位 |
| D7 | 模式互斥用 `mkdir` 锁 + 锁内 pid + 持有者已死则接管 | 信号（TERM/INT/HUP）下 **EXIT trap 不执行**，锁会残留到重启 | 必须在锁目录里写 pid，否则残留锁会永久阻塞 |
| D8 | 4K 下日志写 `/tmp`，由 `h4uvc` 在 `:2324` 提供只读 HTTP | 4K 的硬约束是"不写 SD 卡"，而卡上日志会违反它 | 掉电即失，只能在运行期间抓取；依赖 `usb0` 链路 |
| D9 | 主机侧取流走**用户态 libusb**，不用 AVFoundation | macOS 不向应用暴露 frame-based H.264 | 需要 root 抢接口；崩溃后需拔插 USB |
| D10 | ~~旧版 4K 固件开机强制全局拒绝 SD 写/擦除~~ → **已修订为 D14（运行时武装双模式，2026-12-12）** | 旧方案导致 exFAT VolumeDirty、`C:\DCIM`/`mdb.db` 建库、`fwsm.c` 空间检查（`-5`）和 `updfile_save` 全部失败，**彻底锁死 TF 卡后续刷机并破坏 dashcam**（在片 PTB `PRI=0xf9b24f44 / RFS=0xea1f7e7e` 实证，见 `TF_UPDATE_FAILURE_ROOT_CAUSE.md`） | 已移除旧 `--no-sd-write`/`--webcam-4k` 参数 |
| D14 | **统一 TF-安全双模式固件（2026-12-12）**：开机 `g_4k_mode=0` 全原厂读写，`webcam.sh` 先经 `--prepare-webcam` 确认空闲无过热、写 `/tmp/hero4-4k-arming` 后发 `CSI 0x43=75`（`-br16` 支持 `75..78` 选档，默认 `75`），经 `h4csi check-num 0x4d 13387` 精确核对 4 字节确认后才启动 4K | 同时满足 TF 卡自由刷机/回滚、USB 自动行车记录与 4K 全程零写卡；`sd_script.sh` 与 `h4.sh` 见 `UPDATE/` 立即避让；重启自动复位 `g_4k_mode=0` | 阶段 1–4（刷机、原厂读写、插卡/无卡 USB1 自动开机、二次 TF 刷机、dashcam 硬件 VBUS、macOS/Win11 4K A1–A5 与 OBS 实景）均已于 2026-12-12 实机通过 |
| D15 | **评审 P0 用户态与脚本加固（2026-12-12，源自 `PROJECT_REVIEW_20261212.md`）**：纯电池手动录像零干预；USB 供电中手动停录保持停止直到手动重录或 ≥3 秒断电；诊断卡默认写 `/tmp/hero4-diag.log`，仅精确确认 `dashcam` 且无武装/武装中状态才落卡；`hero4-mode` 严格按字节数校验拒绝多余空行 | 避免纯电池手动录像 3 秒后被误停、避免 USB 调参时与控制器抢快门、彻底消除诊断卡异常分支误写 SD 卡及 `133870` 前缀误判 | 仅改用户态工具与脚本，已随 `-r4/-r5` 实机通过 |
| D16 | **`h4dash` 硬件 VBUS 供电检测（2026-12-12，`-r4` 实机通过）**：优先经只读 `/dev/mem` 读取 Ambarella A9 `VIC_RAW_STA_REG`（物理地址 `0x60003008` bit 0，`USBVBUS_IRQ`） | RTOS `0x03a6fc98` 开机从不初始化 `CSI 0x3d`，且 HERO4 硬件设计在开录瞬间暂停电池充电导致 `/status["2"]` 从 `4` 掉回 `3`（引发 4 秒循环启停）；硬件 VBUS 电平独立于充电与电池电量，插电录像恒为 `1`、拔线瞬间变 `0` | 无需改固件，`h4dash` 以 root 权限只读 `mmap` 单页 `0x60003000`，同时保留 `CSI 0x3d` / `/status["2"]` 兜底 |
| D17 | **`webcam.sh` 仅在 `usb0` 放行 TCP `2324`（2026-12-12，`-r5`）**：`iptables -I INPUT 1 -i usb0 -p tcp --dport 2324 -j ACCEPT` | 原厂 `iptrules` 默认只放行 80/443/8080/8081 并 `DROP` 其余端口，导致主机无法拉取 `h4uvc` `:2324` 只读内存日志 | 仅限 USB 以太网接口 `usb0` 且服务端仅提供 3 个只读路径，不向 Wi-Fi 暴露 |
| D18 | **UVC 1.1 Processing Unit 描述符改为 12 字节（2026-12-12，`-r6` 实机通过）**：`src/h4cam/h4cam.c` 自定义 `struct uvc_processing_unit_uvc11` 补齐 `bmVideoStandards = 0` | Linux 3.8 头文件 `uvc_processing_unit_descriptor` 为 UVC 1.0（11 字节），而 `bcdUVC = 0x0110`；反汇编 Windows 11 `usbvideo.sys`（`0x14003921c`）证实其强制校验 `bLength >= 10 + bControlSize`（12 字节），否则 Event ID 228 / Code 10（`0xC01F0000`） | 仅改可加载内核模块 `h4cam.ko`，无需重刷固件；macOS/Windows/Linux 均更合规 |
| D19 | **Windows bulk 关闭重开 `ep85` 防卡死补丁（2026-12-12，`-r8` 实机 10/10 通过）**：`ambarella_udc_dequeue()` 立即停 IN DMA/清 FIFO，`udc_epin_interrupt` 不因 `cancel_transfer` 误锁 `SET_NAK`，`kick_timer` 兜底解卡 `USB_EP_NAK_STS`，`uvc_video.c` 在 `-ESHUTDOWN` 下不调用 `usb_ep_set_halt()` | Windows 关闭 bulk UVC 时不发 `SET_INTERFACE(3, 0)`，导致 `dequeue()` 遗留 `cancel_transfer=1` 在下次重开首个 `IN` 令牌误置 `USB_EP_SET_NAK` 卡死至 USB 复位；选择性挂起下 `-ESHUTDOWN` 误 halt 亦会锁死端点 | 仅改 `ambarella_udc_h4.ko` 与 `h4cam.ko`，不改 `USB_UDC_REG` 以保留 USB `DATA0/DATA1` 同步位（Win11 10/10 含 15s/20s 挂起恢复实测通过） |
| D20 | **`webcam` 模式硬件 VBUS 门控与拔线 3 秒自动关机（2026-12-12，`-r8` 实机全绿通过）**：`webcam.sh` 武装前先经 `h4dash --has-vbus` 核验硬件 VBUS（`0x60003008` bit 0），`vbus==0` 直接退出保持原厂；`h4uvc` 运行中持续轮询硬件 VBUS，拔线持续 ≥3 秒自动停流、关 `/dev/video0`、清 `CSI 0x43=0`（不 `sync` 零写卡）并调 `/command/system/sleep`，以 `rc=42` 通知 `webcam.sh` 退出重试循环 | 插着 USB 线按电源键关机会立刻再次触发 `boot_reason=9`（USB1 唤醒），若随即拔线且 `webcam.sh` 不判 VBUS 会误武装禁写并切至 4K30 录像待机；统一改为“插线即开、拔线 3 秒自动关机，纯电池开机零干扰” | 仅改 `h4dash`、`h4uvc` 与两版 `webcam.sh`，无需改固件（纯电池零干扰与拔线自动关机均已实机通过） |
| D21 | **`h4uvc` 直连内核 Generic Netlink `"streaming"` 绕过原厂 `gpStream`（2026-12-13，`-r13` 实机 16 / 24 / 30 Mbps 全部通过）**：通过 `src/h4uvc/gp_ipc.{h,c}` 直接解析 `"streaming"` 家族、发 `cmd=3` 注册 PID 与 `cmd=1`（4 B `0/1`）启停 RTOS 流，设置 `SO_RCVBUFFORCE`/`SO_RCVBUF = 4 MiB`（内核翻倍至 8 MiB），自提 `nice -20` 并每轮非阻塞排空最多 64 包；保留 `--gpstream` / `H4UVC_TRANSPORT=gpstream` 供 A/B 对照 | 反汇编 `libgpipc.so`/`gpStream`/内核 `gp_ipc` 证实 H22 的 ~9.5 Mbps 墙源于 `libgpipc.so` 硬编码 128 KiB `SO_RCVBUF` + `gpStream` 每 513 包同步 `system("echo ... > /dev/kmsg")` + UDP 环回拷贝，而底层 RPMSG 环有 2 MiB RX 缓冲（1,024×2,048 B） | 仅改用户态 `h4uvc`（无需重刷固件），直接兼容 `-br16` 与旧统一固件；实机 16 / 24 / 30 Mbps 三档相机侧零丢包且 USB 端到端全帧 VideoToolbox 零错硬解（30 Mbps 连续 14 个 GOP 全为 30 帧，最大单帧 654.7 KB，P 帧均值 107.9 KB） |
| D22 | **方案 2：RTOS 4K30 运行时 GOP `N=15→30` + 默认定档 30 Mbps（2026-12-13，`-gop30-br60` + `-r14/-r15` 实机验收通过）**：`arm_4k_mode()` 武装时写 `gop_n_4k30_std/pt`（`0x03eec578`/`0x03eec58c`）=`30` 并支持 `CSI 0x43 = 75..81`（`8/16/24/30/40/45/60 Mbps`）；`h4cam.ko` `dwMaxBitRate` 提至 `60 Mbps`；保持原厂 CBR（`0x03eec57c = 0`）；结合 H23 摸顶结果（`38.38 Mbps` 物理上限），`-r15` 将 `webcam.sh` 默认定档为 **`30 Mbps`（`78`）** 且仅放行稳态 `8/16/24/30` | 反汇编 `0x03a64318` 与 `0x03a62684` 证实原厂 `N=15, IDR=30` 每秒多出 1 个 528 KB 冗余非 IDR I 帧；改为 `N=30` 后 `IdrInterval=1` 且复用器 EOG 自动同步为 30；实机 30M 对比证实第 15 帧 I 帧彻底消失（`528→107 KB`），IDR `+20%`、P 帧 `+13–14%`、436/436 零错硬解 | 仅在武装态改易失 RAM `.data`，冷启动/TF 刷机/dashcam 保持 100% 原厂；`-r15` 默认 30 Mbps 要求 `-br16` 或 `-gop30-br60` 固件（旧版 `firmware-unified-20261212` 需在卡根放 `hero4-bitrate=8`） |
| D11 | 先用**副编码器**打通链路，再换主编码器（4K `fourk=1`） | 4K 的唯一未验证部分是"链路"，而 848×480 足以验证枚举/协商/拆帧/`0x43` | 非 4K 回退模式（`fourk=0`）描述符（1080p/720p @29.97）与实际副码流（848×480 @25）不一致属历史技术债；统一固件 4K 模式（`fourk=1`）仅声明单帧 3840×2160p29.97 8 Mbps 并强制校验真实 SPS/PTS |
| D12 | 固件实验严格**二分**，一次只加一组改动 | 刷机往返成本高，混改会丢失判读能力 | 轮次多；但本项目已经因为混改浪费过两轮 |
| D13 | Windows 11 底层救砖采用**系统自带 WinUSB + 微软 WHQL RNDIS + 自建 USB 以太网已审计恢复 initrd**（`docs/USB_RECOVERY_GUIDE.md`） | Win11 开启 HVCI，旧版 `libusbK.sys` 有签名兼容风险；相机 SD 故障时上游 `autoreflash.sh` 读卡不可靠且开 telnet 无校验 | 需预先绑定 `4255:0009` 与 `0525:a4a2` 两个精准 INF；收益是完全不依赖 TF 卡、无 root shell、擦前留底 `mtd1` 校准区、全 9 分区写后 `nanddump` 回读 SHA256 校验，2 分 37 秒即恢复原厂 |

---

## 2. 已被证伪的假设（不要重走）

| 编号 | 假设 | 证伪方式 | 正确结论 |
|---|---|---|---|
| H1 | `0x43` 是"传感器/CSI 就绪"信号，应在启动最早期设置 | 2026-10-17、10-18、10-19 三次实机：挂载瞬间调用 → `gpMbox_txopen /to_gpnet ENOENT` → assert → **整个进程组消失** | `0x43` = `CSI_PREVENT_RTOS_DEEP_SLEEP`，作用是抑制 RTOS 挂起；只能在系统稳定后调用 |
| H2 | "日志里没有 UVC 类请求"说明主机没打开摄像头 | 2026-10-17：链路停在 `Bussuspend`，此时 `ambarella_udc_queue()` 对所有请求返回 `-ESHUTDOWN`，URB 根本提交不进去 | 总线挂起时请求到不了设备；判"主机没发"之前必须先确认 UDC 状态是 `Configured` |
| H3 | macOS 能用 ffmpeg/AVFoundation 取到 H.264 | 2026-10-19：AVFoundation 只给 `uyvy422/yuyv422/nv12/0rgb/bgr0`，没有 `avc1`；相机日志里 0 条 UVC 类请求 | 必须用户态驱动 UVC 状态机（`scripts/uvc_raw_macos.py`） |
| H4 | 普通用户可以从 `UVCAssistant` 手里抢回 VS 接口 | `claim_interface(3)` 与 `detach_kernel_driver(3)` 都返回 `Access denied`；`sudo` 下 seize 成功 | 取流必须 root；失败后设备对 libusb 不可见，需拔插 |
| H5 | UVC 视频流接口需要 `alt=1` 才有带宽 | 描述符实测 VS 只有 alt 0，端点是 **bulk 512** | bulk 传输不需要带宽备用设置，`alt 0` 直接 STREAMON |
| H6 | 实测 848×480 是 SPS 改写或采集脚本的 bug | 独立解码一帧得到 848×480；ffprobe 与 NAL 统计一致；上游记录"USB 流用副编码器（与 `.LRV` 同一个），1080 档原生 848×480" | 这是副编码器的真实能力，不是 bug |
| H7 | 刷机失败是 4K payload（351 处改动）的问题 | `firmware-no-sd-write`（32 处，无 4K）同样立刻失败 | 与 4K payload 无关 |
| H8 | 刷机失败是 `UPDATE/` 里的 macOS `._*` 附加文件 | `dot_clean -m .../UPDATE` 后目录只剩 3 个文件、哈希一致，仍立刻失败 | AppleDouble 不是根因（但仍建议每次清理，减少变量） |
| H9 | 刷机失败是卡空间不足 | 清空 `.Trashes` 后 7.3 GiB 可用，正常写入 67 MB，仍立刻失败；且 4K 包当时是完整写入后才失败的 | 空间问题真实存在（导致过三次截断），但不是更新失败的原因 |
| H10 | 刷机失败是镜像内部 CRC 没更新 | 独立复算 5 个分区 CRC + 全局 CRC，两个镜像全部自洽；`patch_firmware.py` 写出前还会用整幅 SHA256 自校验 | 结构层面没有问题 |
| H11 | 用过 `uptime` 或重复 PID 判断相机是否重启 | 日志显示 `/proc/uptime` 跨"关机"延续（Linux 从休眠镜像恢复），PID 494 反复出现 | 只能看本次日志是否从 `S01` 重新开始 |
| H12 | 限时执行可以"后台 `$!` + 看门狗 + `wait`" | 该构造在相机 sh 上会导致脚本在函数处直接退出（本机 dash 可通过） | 需要非阻塞时用 fire-and-forget：`cmd &` 后立即继续，绝不 `wait` |
| H13 | `firmware-usb-wake` 既然刷过一次，就一定还能再刷 | 2026-10-20 原样重刷同一镜像（哈希 `1b43c287…`）立刻失败 | 问题在"发起刷写的固件状态"，不在镜像 |
| H14 | 原厂镜像一定能刷（作为恢复路径） | 2026-10-20 刷 `firmware-stock-restore` 立刻失败 | 恢复路径本身失效；更新入口的可用性与目标镜像无关 |
| H15 | Windows 11 必须用 `libusbK` 驱动才能通信 `4255:0009` | 2026-12-11 Win11（SecureBoot + HVCI 开启）实测：仅绑定系统自带 `winusb.inf` 即以 `14,184 xfers/s` 完成全部 DDR 读写与内核装载，且免第三方 `.sys` | Win11 HVCI 环境下优先用系统自带 WinUSB |
| H16 | 机箱前置 USB 口在无电池底层模式下足够稳定 | 2026-12-11 实测：前置口（经 ASMedia `VID_174C&PID_2074` 内部 Hub）DDR 初始化成功但连写到第 744 字（`0xc0000b9c`）超时锁死；换主板后置 `ROOT_HUB30` 后零错误完成全量装载 | 无电池 USB 线刷必须接主板后置原生 USB 口 |
| H18 | 锁死刷机的相机当时运行的仍是 `firmware-usb-wake`（旧文档推断） | 2026-12-12 对恢复前在片 PTB `data-000.bin` 做精确分区 CRC32 核验：`PRI=0xf9b24f44 / RFS=0xea1f7e7e` 与旧版 `--webcam-4k` 100% 一致（`usb-wake` 为 `0x6b14e294 / 0x6f3aeb85`） | 旧 `webcam-4k` 已由 PBA 写入 NAND，在其重启收尾阶段因开机全局 SD 禁写失败并永久锁死后续 TF 刷机 |
| H19 | HERO4 `v05.00.00` 的 `/gp/gpControl/setting/*` 与 `/command/*` 成功时返回 `{"status":0}` | 2026-12-12 反汇编原厂 `libgpCtrlD.so`（`_Z22http_output_empty_json @ 0x24448`）与 `cgi-bin/gpControl`：设置与命令成功返回 **`{}\n`**，`/execute` 返回 `{"status":"0"}`（字符串） | 必须用 `json.h` 中的 `command_accepted()`（拒绝 `gperr`，接受 `{}` / `"0"` / `0`）并配 `/status` 回读校验 |
| H20 | macOS 能识别的 UVC 1.1 描述符在 Windows 11 `usbvideo.sys` 下也必然能启动 | 2026-12-12 Win11 Build 26100 实测 `MI_02` 报 Code 10 / Event ID 228；反汇编 `usbvideo.sys` `0x14003921c` 证实其严格要求 `bcdUVC >= 0x0110` 时 Processing Unit `bLength >= 10 + bControlSize`（12 B），拒绝 Linux 3.8 11 B UVC 1.0 结构体 | 必须使用 UVC 1.1 12 字节 `uvc_processing_unit_uvc11`（`-r6` 修复后 Win11 免驱一次通过） |
| H21 | Windows DirectShow `-c:v copy` 输出 0 字节说明摄像头没发关键帧 | 2026-12-12 Win11 实测加 `-copyinkf` 后立即可抓 1800 帧 / 60 个完整 SPS+PPS+IDR GOP（0 解码错）；原因系 DirectShow 未对 UVC frame-based H.264 设置 `IsSyncPoint`，`ffmpeg` 默认丢弃无 `AV_PKT_FLAG_KEY` 标记的包 | DirectShow 原始拷贝需加 `-copyinkf`；正常解码端（ffmpeg 解码 / OBS）直接按 Annex-B SPS/PPS/IDR 正常出图 |
| H22 | 在保留原厂 `gpStream` 转发路径下，仅调大 RTOS 4K30 主编码器码率（如 16 Mbps）即可直接提高 UVC 输出画质 | 2026-12-12 实机刷入 `-br16` 固件并测试 16 Mbps（`CSI 0x43=76`）：即使未开 USB 传输（`streaming=0`）且内核 `rmem_max/wmem_max` 已提至 4 MiB，原厂 `gpStream` 搬运 300 帧仍耗时 12.45 秒（仅 **24.1 fps / ~9.0–9.5 Mbps**，丢包约 20%），主机 `COMMIT` 开流瞬间 0 包并触发 USB 断开；同一固件+卡包仅将 `hero4-bitrate` 改为 `8`（`CSI 0x43=75`）立刻恢复 5.2s / 150 帧 / 7.74 Mbps 正常出流（证据 `build/logs/camera-h4uvc.log`）。2026-12-13 反汇编进一步证实根因在用户态：`libgpipc.so`（`0xba0`）硬编码 128 KiB `SO_RCVBUF`（装不下 16–30 Mbps 约 300–655 KiB 的 4K IDR/I 帧突发），且 `gpStream`（`0x9274`/`0x99ac`）每 513 包同步 `system("echo ... > /dev/kmsg")` 阻塞几十毫秒，导致内核 `gopro_chan_cb`（`0x4028d2bc`）`netlink_unicast(..., MSG_DONTWAIT)` 丢弃每个 IDR 尾包 | 原厂 `gpStream` 路径上限仅 ~9.5 Mbps；**已于 `-r13`（D21）通过 `h4uvc` 直连内核 Generic Netlink `"streaming"`（8 MiB `SO_RCVBUF`）彻底绕过 `gpStream`，并于 2026-12-13 实机端到端通过 16 / 24 / 30 Mbps 全部三档**（三档均零丢包、VideoToolbox 100% 零错硬解，证据 `build/logs/r13-{16m,24m,30m}-boot/camera-diag.log` 与 `build/capture/uvc-4k-{16m,24m,30m}-r13.h264`） |
| H23 | 绕过 `gpStream` 直连内核 Generic Netlink 后，RTOS 4K30 可以一路拉满到原厂录卡码率 45 / 60 Mbps 实时输出 | 2026-12-13 在 `-gop30-br60` + `-r14` 上实机阶梯测试：① **60 Mbps**（`build/logs/r14-60m-gop30-boot/camera-diag.log`）：未过热（`status[6]=0`），开流约 12.3 s 后因积压撑爆 RTOS 编码缓冲停流（`no stream`）；② **45 Mbps**（`build/logs/r14-45m-gop30-boot/camera-diag.log`）：`ipc_gaps=0, enobufs=0`（零 Netlink 丢包），但连续接收 300 帧（53 MB）耗时 11.70 s = **`25.64 fps / 38.38 Mbps`**，净积压 `~6.6 Mbps` 约 32.7 s 后触发 `status[43]=32` 停流 | **RTOS TS → RPMSG 中断 → 单核 ARM Linux 3.8 Generic Netlink + TS 拆包** 的端到端物理排空上限精确为 **`38.38 Mbps`**（~3,650 包/秒）；40/45/60 Mbps 均超出物理极限；**`30 Mbps + N=30 GOP`** 留有 ~22% CPU/IPC 安全余量，为 HERO4 Black 最优生产档（已在 `-r15` 设为默认） |

---

## 3. 仍然开放的判断（未定论）

| 编号 | 问题 | 现有证据 | 需要什么才能定论 |
|---|---|---|---|
| Q1 | 相机侧 SD 更新入口是否真的被补丁破坏？ | **已 100% 定位根因（2026-12-12）**：在片 PTB `PRI=0xf9b24f44 / RFS=0xea1f7e7e` 证实为旧 `--webcam-4k`；RTOS `fwsm.c` / `updfile.c` / `PrFILE2` 反汇编完整证明开机无条件 SD 禁写锁死 TF 更新，见 `TF_UPDATE_FAILURE_ROOT_CAUSE.md` | 已结案并重构为统一 TF-安全双模式固件 |
| Q2 | 能否在同一固件中兼顾 TF 刷机、dashcam 与不写卡 4K？ | **已实机全部证实（2026-12-12）**：统一固件 `build/firmware-unified-20261212/` 实测二次 TF 刷机、dashcam 硬件 VBUS 行车记录与 macOS/Win11 4K A1–A5（含 10 分钟 17,985 帧零解码报错）全部通过 | 已结案 |
| Q3 | 25 fps 是档位问题还是副编码器上限？ | 仅涉及旧非 4K 副编码器；4K 主编码器模式已实测稳定 **29.975 fps**（Win11 10 分钟 17,985 帧） | 非 4K 历史项（已由 4K 主码流取代） |
| Q4 | 848×480 能否提升到 1280×720？ | 4K 主码流方案已直接实机达成真 **3840×2160p29.97**，不再依赖副编码器 720p | 已由 4K 主码流取代 |
| Q5 | dashcam 状态机在实机是否成立？ | **已实机通过（2026-12-12，`-r4` 硬件 VBUS）**：证据 `build/logs/h4-diag-dashcam-20261212-r4-pass.log` | 核心已结案（`-r9` 改为 5 分钟循环，长周期跨窗覆盖待耐久测） |
| Q6 | 4K 主编码器是否需要独立的时间状态初始化？ | **已实机通过（2026-12-12）**：4K 主码流经 macOS 与 Win11 连续 10 分钟实测（17,985 帧，0 解码错误）证明当前注入初始化完全稳定 | 已结案 |

---

## 4. 从事故里学到的操作纪律

| 事故 | 教训 |
|---|---|
| 相机侧诊断脚本静默退出（无任何输出） | 缺工具（`mktemp`）会让脚本无声失败。任何脚本先探测命令是否存在，每步写编号标记 |
| `cp` 三次被截断（35 MB / 3.7 MB / 63.9 MB） | 写卡后必须**重算哈希**；`df` 先看空间；`.Trashes` 会吃掉看似空闲的空间 |
| `dot_clean -m /Volumes/<VOL>` 失败 | 卷级操作会被 `.Trashes` 的 TCC 保护挡住，只对 `UPDATE/` 做 |
| 一次 `sudo` 取流崩溃 | 每次失败都要拔插 USB。上机前先把脚本静态校验（结构体大小、端点对象类型、切片偏移）跑通 |
| 连续两轮混改固件 | 一次只加一组改动，否则失败后无法定位 |
| 把"没有请求"当成"主机没动作" | 先确认设备处于 `Configured`，再看有没有类请求 |
