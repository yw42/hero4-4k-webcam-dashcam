# 离线验证结果

2026-10-12，本机 macOS arm64。相机执行/刷机次数：0。

- 容器：主固件全局 CRC 及 5 分区 CRC 通过；主固件/加载器/配置成员 SHA-256 通过。
- 固件自检：6 项通过，覆盖修改范围/不相关分区、坏包和截断、重复补丁、成员身份/重复/路径/大小/缺失、ZIP 元数据不同及输出覆盖拒绝；新增 USB 启动分支的 ARM 指令、直接返回与调用方跳过第二阶段的校验，以及错误指令/截断/重复应用拒绝。
- 模式派发：3 项通过，覆盖缺失与恶意/无效配置不产生副作用、两个模式互斥、重复挂载不产生第二个进程、重复运行不使用旧 RAM 副本。
- C 状态机及 JSON：ASan/UBSan + `-Wall -Wextra -Werror` 通过；覆盖 3 秒防抖、停录重试、忙碌收尾、来电恢复、未知状态、SD/电池/过热门控、重复字段、设置/状态分离、空值、溢出、截断、10,000 组固定种子输入。
- 源码交叉编译：GCC 4.7.3、ARM EABI5；h4csi/h4dash/h4uvc 和 7 个运行模块已生成。
- 链接核验：内核导出表、运行模块导入依赖、vermagic 和原厂共享库符号/glibc 版本通过，无未解析的必要符号。
- Shell 语法检查通过。

命令：`bash scripts/run_checks.sh /path/to/UPDATE.zip`。本轮完整日志 `build/checks-usb-wake.log`（9 项 Python 测试及 C/Shell/链接检查通过）；已有 ARM 构建日志 `build/build-all.log`，报告 `build/module-check.json`。本轮未改驱动或用户程序，复用已构建文件并重新核验链接及哈希。

USB 分支回归测试先在未修改固件上失败，实施补丁后通过。REA/Ghidra 重新分析原厂策略与调用方，证据保存于 `build/rea-usb-wake.json`。这是静态指令和路径核验，未模拟整个相机或执行 ARM 固件。

生成的 `build/firmware-usb-wake/UPDATE/` 三个成员已按 manifest 读回校验 SHA-256，主固件全局与 5 个分区 CRC 通过。`build/card-usb-wake/` 的文件哈希已读回核验，不含 UPDATE 或激活配置；单独复制运行卡不能启用来电开机。

本记录不包含真实 USB 描述符枚举、Windows/Linux OBS 画面、循环覆盖、断电 MP4 完整性、启动耗时、温度/丢帧、20 次电源循环或 2 小时连续运行。USB1 正常启动策略已实现，真实关机后 USB 来电唤醒不属于硬件通过项。

---

# 实机结果（2026-10-16）

首次实机刷入 `build/firmware-usb-wake/`，本机 macOS + 原厂 HERO4 Black。

## 已通过

- **USB 来电自动开机生效**：带电池关机后只插已通电 USB 线、不按任何键，相机自动开机并进入完整相机界面；充电器与 Mac 两端表现一致。原厂该状态下为静默充电，差异明确。
- **原厂功能无回归**：按键开机、手动录像与回放、设置修改、电脑读卡全部正常。
- **补丁位于镜像中的静态确认**：`build/firmware-usb-wake/UPDATE/camera_firmware.bin` 中可直接检出挂载钩子 `[ -f $2/h4.sh ] && sh $2/h4.sh &`；调用方为 `/usr/local/share/script/sd_script.sh mount /tmp/fuse_d c: ambafs`。

## 已定位缺陷（硬件发现）

- **相机 rootfs 不含 `mktemp(1)`**。发布版 `sdcard/h4.sh` 用 `R=$(mktemp -d /tmp/hero4-runtime.XXXXXX)` 创建 RAM 运行时目录，导致自定义服务每次都在该行 `exit 1`，无任何外部可见反馈。已修正为 `R=/tmp/hero4-runtime.$$` 加 `mkdir -p`；挂载钩子、`hero4-mode` 校验与互斥锁本身均工作正常。
- **`h4csi set 0x43 1` 被误用为启动门禁**。硬件日志显示该调用在挂载钩子触发时（开机早期）长时间不返回，且循环内没有任何失败记录，服务因此永久停在此处。经比对：`0x43` 按键表是 `CSI_PREVENT_RTOS_DEEP_SLEEP`（抑制 RTOS 挂起），`h4dash` 也只在关机分支用它放行/恢复睡眠；上游原项目把同一调用放在模块装载与 `ifconfig` **之后**单次执行，从不作为就绪门禁。已改为：`h4.sh` 中限时 8 秒、最多 2 次、失败非致命，启动不再被其阻塞；`webcam.sh` 在模块装载后限时重试 3 次。
- **卡包二进制曾过期**：`build/card-usb-wake/` 内的 `h4cam.ko`（`e0c09a5f…`）与 `h4uvc`（`1a37f24e…`）与 `build/module-check.json` 记录的当前构建（`5a326dc7…` / `b1ebbd87…`）不一致，说明该卡包未随构建更新。已用 `scripts/assemble_card.py` 重新组装为 `build/card-usb-wake-r3/`，其 7 个模块与 `build/modules` 逐一哈希一致。

## 观测手段

相机侧日志位于 `/tmp`、掉电不保留，运行包不提供 shell 且不主动写卡，因此在修正前无法观测服务内部状态。现采用诊断包 `build/card-diag-r2/`（逻辑与发布版一致，仅 `h4.sh` 与 `h4/webcam.sh` 换成把执行过程写入卡根目录 `h4-diag.log` 的版本；10 个二进制与发布版逐字节一致）获取掉电保留的相机侧执行记录。该诊断会向 SD 卡写入日志，仅限 webcam/usb-wake 阶段，与 4K「不写卡」约束无关。

## 仍未验证

UVC 枚举与画面、4K 主码流、逐帧帧率、SD 写入路径追踪、循环覆盖、断电 MP4 完整性、启动耗时统计、温度/丢帧、20 次电源循环与 2 小时运行。

## 环境注意

本机沙箱禁止在 `/tmp` 下执行 `rmdir`，导致 `tests/test_dispatch.py::test_each_mode_exclusive_and_no_stale_ram` 在本机出现假失败（互斥锁残留）。已用同一位置对照实验确认：未修改的旧脚本表现完全相同，故与本次改动无关。反证：相机侧日志显示间隔 15 秒的两次调用都能成功抢占同一把锁，说明相机上 `rmdir` 正常。

---

# 离线验证结果（2026-12-12 统一 TF-安全双模式改造）

2026-12-12，本机 macOS arm64 + Docker `hero4-build`（`--platform linux/amd64`，GCC 4.7.3）。**本轮相机执行/刷机次数：0（所有新改动均属离线已验证、实机未验证）。**

- **全量交叉编译**：`build_modules.sh`、`build_h4cam.sh`、`build_udc.sh`、`build_tools.sh`（`h4csi`/`h4dash` 链接 `-lcsi -lrt`）、`build_h4uvc.sh`、`build_rtos4k.sh`（`stream.c` + `gates.S` 产出 1,308 B `stream.bin`）全部零报错通过。
- **二进制兼容性核验（`verify_build.py`）**：`missing_symbols: {}`、`wrong_vermagic: {}`、`unresolved_user_symbols: {}`；`h4csi`（`GLIBC_2.4`）、`h4dash`（`GLIBC_2.7`）、`h4uvc`（`GLIBC_2.17`）全部兼容原厂 `v05.00.00` rootfs。
- **C 单元测试（ASan/UBSan + `-Wall -Wextra -Werror`）**：
  - `dashcam_test`：新增手动电池开机防误关机、`command_accepted()` 对 `{}\n`/`{"status":"0"}`/`{"status":0}`/`gperr` 验证，通过。
  - `rtos4k_test`：新增未武装态（原厂保底）与 `arm_4k_mode()` 运行时武装 + `CSI 0x4d=0x344b` ACK + 4K 内存 TS 全生命周期检查，通过。
  - `uvc_video_test` 与容器内 `uvc_control_test`：全部通过。
- **Python 单元测试（`bash scripts/run_checks.sh firmware/UPDATE.zip`）**：22/22 项全部通过，覆盖：
  - `test_dispatch.py`：`UPDATE/` 避让、`hero4-fw-unified` 双模式分派、4K 诊断日志零写卡、`webcam.sh` `CSI 0x43=75 → 0x4d=13387` 武装成功与无 ACK 时 fail-closed 退出；
  - `test_firmware.py`：统一固件（`372a6d51…`）与 `usb-wake-only`（`01e2cd9f…`）5 分区/全局 CRC、`sd_script.sh` `UPDATE/` 避让、旧 `--no-sd-write`/`--webcam-4k` 拦截；
  - `test_rtos4k.py`：14 处运行时门控 ARM 分支逐条反汇编核验、开机默认 `g_4k_mode=0` 与原厂 `record_muxer_open`/4K 表字节零篡改；
  - `test_usb_backup.py`：全部通过。
- **Shell 语法检查**：`scripts/*.sh`（`bash -n`）与 `sdcard/h4.sh`、`sdcard/h4/*.sh`、`sdcard-diag/h4.sh`、`sdcard-diag/h4/*.sh`（`sh -n`）全部通过。
- **新产物逐文件 SHA256 回读核验**：
  - `build/firmware-unified-20261212/`：3/3 成员匹配 `patch-manifest.json`（`camera_firmware.bin` `372a6d51d80b10f0da7ea60e26b24bdefdab25f80f33769126c67777f3155209`）。
  - `build/card-unified-20261212/`：13/13 文件匹配 `card-manifest.json`。
  - `build/card-diag-unified-20261212/`：15/15 文件匹配 `h4-diag-manifest.json`。

## 阶段 2（N2 行车记录）实机调试与通过记录（2026-12-12）

- **问题 1（`-r2` 场景 B/C 无反应且日志停在 `S15`）**：
  - RTOS `section_1` 反汇编实证：`0x03a6fc98` 开机仅初始化 `CSI 0x2b`/`0x2c`，**从不初始化 `CSI 0x3d`**，仅在 `0x03a6fc60` 供电发生变化时写入；因此插电开机时 `CSI 0x3d` 恒为 `0`。同时 `ambafs` 对未关闭的长驻 fd 不更新 exFAT 目录大小导致日志丢失。
  - 修复：`h4dash` 改为 `_IONBF` + `fsync`，诊断 `h4.sh` 改为逐行 `open/write/close` 落盘，并接入 `/status["2"] == 4`。
- **问题 2（`-r3` 场景 B 每 4 秒循环启停，`build/logs/h4-diag-dashcam-20261212-r3.log`）**：
  - 实机日志证实 HERO4 Black 硬件设计在开录瞬间暂停电池充电，导致 `/status["2"]` 立刻从 `4` 掉回 `3`，3 秒后被误判为断电停录、停录又恢复 `4` 形成 4 秒死循环。
  - 彻底修复（`-r4`）：从已验证的 `ambarella_udc_h4.ko` 与 A9 内核头（`# CONFIG_PLAT_AMBARELLA_AHB_APB_HIGH is not set`，`VMSPLIT_1G`）核实 `VIC_RAW_STA_REG` 物理地址为 `0x60003008`（bit 0 = `USBVBUS_IRQ`），`h4dash` 通过只读 `/dev/mem` `mmap` 直接读取硬件 VBUS 电平。
- **阶段 2 实机全绿证据**（[h4-diag-dashcam-20261212-r4-pass.log](h4-diag-dashcam-20261212-r4-pass.log)）：
  - 纯电池开机待机与手动录像零干扰（场景 A ✅）；
  - USB 充电头通电自动开机、`vbus_init mmap=ok vbus=1` → 自动配置 20 分钟循环录像并持续录 22.25s（`G0110048.MP4`，83.9 MB，`ftyp+moov` 完整，`1920x1080`）（场景 B ✅）；
  - 录像中手动按快门停录后保持 `mstop=1` 待机 **14.66s 不抢录**，再按快门立即恢复接管 ✅；
  - 拔掉 USB 瞬间 `vbus=0` → **3.35s** 发 `shutter?p=0` 停录封包（`G0120049.MP4`，59.1 MB，**15.64s**，`ftyp+moov` 完整）→ 空闲 **2.10s** 后 `sync` + 复查 + `CSI 0x43=0` + `/command/system/sleep` 安全关机，`S16 rc=0`（场景 C ✅）。

## 阶段 3（N3 4K 零写卡摄像头）实机通过记录（2026-12-12）

- **A1 武装与预设**：`hero4-mode=webcam` 直连 Mac 原生 USB 口自动开机，实机经 `http://169.254.77.1/gp/gpControl/status` 确认 `mode=0/0`、`res=1 (4K)`、`fps=8 (30p)`、`fov=0 (Wide)`、`ntsc=0`、`recording=0`、`stream_enable=1`（`h4cam.ko fourk=1` 与 `h4uvc --4k` 拉起本身即证实 `CSI 0x43=75 → 0x4d=13387` 精确 4 字节握手通过）。
- **A2 描述符与协商**：`uvc_raw_macos.py info/stream` 实测识别 `1d6b:0104`（High-Speed），单格式 frame-based H.264 单档 **`3840x2160 @29.97 fps`**，PROBE/COMMIT 协商 `maxframe=2097152` 完全一致。
- **A3 真实 4K 码流与全帧硬解**：抓取 `build/capture/uvc-4k-20261212.h264`（10,002,007 B，**10.2s 共 300 完整帧 = 29.55 fps，稳态 8.04–8.07 Mbps**）；真实 SPS 解析为 **`High (100) @ Level 5.1, 3840x2160 逐行, vui=3003/180000 (29.970 fps)`**；Apple VideoToolbox 硬解 **300/300 完整帧零报错**，导出第 60 帧目视画面清晰无花屏。
- **A4 零写卡前后比对**：对比 `build/logs/sd-before-4k-20261212.txt` 与 `build/logs/sd-after-4k-20261212.txt`——**无 `h4-diag.log`、无任何新增/修改视频文件、`MISC/version.txt` 哈希完全不变**；仅开机武装前原厂 `SdTask` 挂载刷新了 5 KB `mdb.db` 索引（与统一固件开机保原厂挂卡设计一致）。
- **额外发现与 `-r5` 修复**：实测 `:2324` 内存日志服务被原厂 `iptrules`（仅放行 TCP 80/443/8080/8081）拦截；已在两版 `webcam.sh` 补齐仅限 `usb0` 的 `iptables -I INPUT 1 -i usb0 -p tcp --dport 2324 -j ACCEPT` 并产出 `build/card-unified-20261212-r5/` 与 `build/card-diag-unified-20261212-r5/`。

## 阶段 4（Windows 11 Build 26100 免驱 4K 与 10 分钟 A5 稳态）实机通过记录（2026-12-12）

- **问题 1（`-r5` 在 Windows 11 报 Code 10 / `0xC01F0000` / Event ID 228）**：
  - 相机接入 Windows 11 Build 26100 测试机后复合设备 `1d6b:0104` 枚举正常，但 `MI_02`（`GoPro HERO4` / `usbvideo.inf`）启动失败，`Microsoft-Windows-USBVideo/Operational` 记录 Event ID 228（`UsbVideo camera has invalid configuration`）。
  - 直接反汇编 `usbvideo.sys` 描述符校验入口 `0x14002ff9c` → `0x14003921c`（Processing Unit 校验）精确定位到唯一被拒项：当 `bcdUVC >= 0x0110`（UVC 1.1）时，Windows 强制要求 `bLength >= 10 + bControlSize`（12 字节，含 UVC 1.1 表 3-8 `bmVideoStandards`）；原 `src/h4cam/h4cam.c` 使用 Linux 3.8 UVC 1.0 结构体（11 字节）。其余 10 个描述符逐一核验合规。
  - 修复（`-r6`，无需重刷固件）：在 `src/h4cam/h4cam.c` 定义 `struct uvc_processing_unit_uvc11`（12 字节，`bmVideoStandards = 0`），重编 `h4cam.ko` 并加回归测试。
- **Windows 11 免驱枚举 + DirectShow 4K 实机全绿（`-r6`）**：
  - `pnputil /enum-devices /connected /class Camera`：`GoPro HERO4` 由系统自带 `usbvideo.inf` 免驱启动，`Status: OK`（`CM_PROB_NONE`），零 Event ID 228。
  - `ffmpeg -f dshow -list_options` 识别单档 `vcodec=h264 3840x2160 @ 29.97 fps (tv, bt709/bt709)`。
  - **60 秒实测**：抓取 `1,800 帧 / 60.09s`（`29.96 fps`），`60,000,212 B`（`57.22 MiB / 8.00 Mbps`），`60` 个完整 30 帧 GOP，首个 IDR 起 `1,771 / 1,771` 帧全量解码 **`DECODE_ERRORS = 0`**；抽帧目视锐利清晰无花屏。
  - **10 分钟 A5 稳态实测**（日志 `build/logs/win11-a5-10min-20261212.log`）：连续 600s 抓取 **`17,985 帧`（实测 `29.975 fps`）**、`599,479,412 B`（`571.71 MiB / 7.99 Mbps`，每 30 秒增量稳定在 `28.5–28.75 MiB`）、`599` 完整 GOP；全量解码耗时 61.3s，**`DECODE_ERRORS = 0`**，全程无丢帧累积、无热降频、无内存耗尽。
- **问题 2（Windows bulk 关闭重开偶发卡死，`-r8` 实机 10/10 通过）**：
  - 实测发现应用关闭后再打开偶发卡死在等待首帧，`pnputil /restart-device`（USB 复位）后 2.77 秒即恢复 30 fps。
  - 根因：Windows 关闭 bulk UVC 时不发 `SET_INTERFACE(3, 0)`；若关闭瞬间 `ep85` 正在 TX DMA（`ep->dma_going == 1`），下次 `COMMIT` 触发 `stream_off → ambarella_udc_dequeue()` 仅置 `ep->cancel_transfer = 1` 而未停 DMA/未清 FIFO，导致下次首个 `IN` 令牌走 `udc_epin_interrupt` 误置 `USB_EP_SET_NAK` 并永久卡死（且 `kick_timer` 仅检查中断屏蔽位未查 `USB_EP_NAK_STS`）；此外 Windows 选择性挂起下 `usb_ep_queue` 返回 `-ESHUTDOWN` 时 `uvc_video.c` 会误调用 `usb_ep_set_halt(ep)`。
  - 修复与实机验收（`-r8`）：修改 `src/ambarella_udc/ambarella_udc.c`（`dequeue` 立即停 IN DMA/清 FIFO 并指向 `dummy_desc`、`epin` 中断不再误锁 `SET_NAK`、`kick_timer` 补查 `stuck_nak`、`CLR_STALL` 清 `ep->halted`）与 `src/h4cam/uvc_video.c`（`-ESHUTDOWN` 不 halt 端点）。实机在 Windows 11 Build 26100 跑完 **10 轮连续开关流 + 两轮选择性挂起（15s / 20s `PowerDownDevice`）恢复压测，10/10 全部一次通过**（每轮 `3.30–5.27s`，全程零超时、零 `pnputil /restart-device`，日志 `build/logs/win11-reopen-10x-r8-20261212.log`）。
- **问题 3（插着 USB 线关机后 2 秒内拔线导致被 `boot_reason=9` 重新唤醒并误入 4K30 录像待机界面，`-r8` 实机全部通过）**：
  - 根因：插着 USB 5V 按电源键关机后，PMIC 立即按 `boot_reason=9` 再次唤醒；若 2 秒内拔线变为纯电池开机，原 `webcam.sh` 未判硬件 VBUS，仍会武装 4K 禁写并切至 4K30 录像界面。
  - 修复与实机验收（`-r8`）：在 `h4dash` 新增 `--has-vbus` 硬件 VBUS 检测并在两版 `webcam.sh` 武装前门控；在 `h4uvc` 接入 `0x60003008 bit 0` 硬件 VBUS 监测，拔线持续 ≥3 秒自动停流、清 `CSI 0x43=0`（不 `sync` 零写卡）并调 `/command/system/sleep` 后以 `rc=42` 退出，两版 `webcam.sh` 收到 `rc=42` 立即退出循环。实机验证：① 卡留 `hero4-mode=webcam` 下**纯电池手动开机零干扰**（不切模式、正常拍照录卡）；② 4K 摄像头模式下**直接拔 USB 线约 3–5 秒自动安全关机且不再重新开机**。

- **Windows 11 + OBS Studio 33.0.3 实景 4K 预览验收通过（2026-12-12）**：
  - 在 Windows 11 26H2（i5-13490F / NVIDIA RTX 3060 Ti）测试机静默安装 **OBS Studio 33.0.3**，创建 `GoPro4K` 配置（`3840x2160 @ 30000/1001`、NV12、Rec.709 Partial）与 `GoPro HERO4 4K`（`dshow_input`，Device Default + NVDEC 硬件解码）。
  - 日志（`build/logs/win11-obs-33-4k-preview-20261212.log`）确认 `win-dshow` 直接协商 `3840x2160 / 29.97 fps (interval 333667) / H264 / hardware decode: enabled`，首 ~2.3s 等待首个完整 IDR 锁定后全程零解码报错；通过本地 OBS WebSocket 实测 **`videoActive=true`、`sourceWidth=3840 / sourceHeight=2160`、`activeFps=29.970`、`averageFrameRenderTime=1.72–2.24 ms`、`renderSkippedFrames=0 / 374`、`cpuUsage=1.46–1.99%`**，相隔 5 秒两帧 SHA256 动态刷新，抓取原生 `3840x2160` 渲染画面目视锐利清晰无花屏。

## 方案 1（`h4uvc` 直连内核 Generic Netlink `"streaming"`，`-r13`）离线与 16 / 24 / 30 Mbps 全档位实机验证记录（2026-12-13）

- **改动范围（免重刷固件）**：新增 [src/h4uvc/gp_ipc.h](../src/h4uvc/gp_ipc.h) 与 [src/h4uvc/gp_ipc.c](../src/h4uvc/gp_ipc.c)，在 [src/h4uvc/h4uvc.c](../src/h4uvc/h4uvc.c) 中默认直连内核 Generic Netlink `"streaming"` 通道（4 MiB `SO_RCVBUF` 内核翻倍至 8 MiB、自提 `nice -20`、清理残留 `gpStream`、每轮最多 64 包非阻塞排空、统计 `ipc_gaps`/`enobufs`/实时 fps & Mbps，并保留 `--gpstream` / `H4UVC_TRANSPORT=gpstream` 供 A/B 对照）。
- **离线验证结果**：
  - 宿主机 C ASan/UBSan（`-Wall -Wextra -Werror`）：`dashcam_test`、`rtos4k_test`、`uvc_video_test`、新增 [tests/gp_ipc_test.c](../tests/gp_ipc_test.c) **4/4 全绿通过**；
  - Docker `hero4-build` Linux 宿主测试：`scripts/check_uvc_control.sh` 通过；
  - ARM 交叉编译：`build/tools/h4uvc`（42,844 B，SHA256 `00445698378a8483403d2f19855f7dfcb301b7840314246151397f1b138add7b`），`scripts/verify_build.py` **零缺失符号 / 零错误 vermagic / glibc 兼容（≤2.17）**；
  - Python 单测与 Shell 语法：`test_dispatch`、`test_firmware`、`test_rtos4k` **22/22 通过**，全部 `scripts/*.sh`、`sdcard/`、`sdcard-diag/` 语法通过（`test_usb_backup.py` 因当前宿主机 `127.0.0.1:2324` 端口被其他进程占用未能绑定，与本次改动无关）；
  - 新组装卡包：`build/card-unified-20261213-r13/` 与 `build/card-diag-unified-20261213-r13/`。
- **16 / 24 / 30 Mbps 实机端到端全部通过（2026-12-13，`-br16` 固件 `2542262d…` + `card-diag-unified-20261213-r13`）**：
  - **16 Mbps（`hero4-bitrate=16`, `CSI 0x43=76`）**：
    - 相机侧（`build/logs/r13-16m-boot/camera-diag.log`）：`direct gp_ipc netlink ready: family=23 pid=768 rcvbuf=8388608`；130 s 接收 **`3,900` 帧（`247 MB`）**，稳态 **`29.97–30.01 fps / 15.96–16.06 Mbps`**，**`dropped=0, ipc_gaps=0, enobufs=0`**；
    - macOS USB UVC bulk（`build/capture/uvc-4k-16m-r13.h264`，`29,885,261 B`）：15.0 s 实抓 **`447` 完整帧 / `29.78 fps` / `15.93 Mbps`**，15/15 完整 IDR（IDR 均值 `426.9 KB`、最大 `452.2 KB`，半 GOP I 帧最大 `463.9 KB`，P 帧均值 `52.6 KB`）；Apple VideoToolbox **`447/447` 完整帧（`3840x2160`）零报错硬解**；且会话后检卡无 `h4-diag.log`、无 `DCIM` 写入。
  - **24 Mbps（`hero4-bitrate=24`, `CSI 0x43=77`）**：
    - 相机侧（`build/logs/r13-24m-boot/camera-diag.log`）：60 s 接收 **`1,800` 帧（`171 MB`）**，稳态 **`29.94–30.00 fps / 23.97–24.00 Mbps`**，**`dropped=0, ipc_gaps=0, enobufs=0`**；
    - macOS USB UVC bulk（`build/capture/uvc-4k-24m-r13.h264`，`43,476,010 B`）：15.1 s 实抓 **`435` 完整帧**（首 ~0.5 s IDR 锁帧后每 2.0 s 严格 `+60` 帧 = `30.00 fps` / 稳态 `~24.0 Mbps`），15/15 完整 IDR（IDR 均值 `530.7 KB`、最大 `542.4 KB`，P 帧均值 `81.9 KB`）；Apple VideoToolbox **`435/435` 完整帧（`3840x2160`）零报错硬解**。
  - **30 Mbps（`hero4-bitrate=30`, `CSI 0x43=78`）**：
    - 相机侧（`build/logs/r13-30m-boot/camera-diag.log`）：70 s 接收 **`2,100` 帧（`250 MB`）**，稳态 **`29.97–30.01 fps / 29.96–30.05 Mbps`**，**`dropped=0, ipc_gaps=0, enobufs=0`**；
    - macOS USB UVC bulk（`build/capture/uvc-4k-30m-r13.h264`，`54,027,156 B`）：15.0 s 实抓 **`432` 完整帧**（首 ~0.6 s 锁帧后稳态 `~30.0 fps / ~30.0 Mbps`），连续 14 个 GOP 长度严格全为 `30`（`[30]*14`），IDR 均值 `510.0 KB`、最大 `599.0 KB`，半 GOP I 帧最大 **`654.7 KB`**，P 帧均值 **`107.9 KB`**（原 8 Mbps 的 5 倍以上）；Apple VideoToolbox **`432/432` 完整帧（`3840x2160`）零报错硬解**（三档采集文件末尾均各含 1 个 15.0 s 定时器截断在首个 `16,382 B` bulk 包的未完结尾帧，属 `uvc_raw_macos.py` 正常收尾）。

## 方案 2（RTOS 4K30 GOP `N=30` + 摸顶 45 / 60 Mbps + 默认定档 30 Mbps，`-gop30-br60` + `-r14/-r15`）实机验证记录（2026-12-13）

- **改动范围**：
  - RTOS 载荷（[src/rtos4k/stream.ld](../src/rtos4k/stream.ld)、[gates.S](../src/rtos4k/gates.S)、[stream.c](../src/rtos4k/stream.c)）：`hook_csi_deep_sleep` 接受 `CSI 0x43 = 75..81`（`0x4b..0x51` → `8/16/24/30/40/45/60 Mbps`），`arm_4k_mode()` 运行时同步将易失 RAM 4K30 GOP `N`（`0x03eec578` / `0x03eec58c`）由原厂 `15` 调为 `30`（`IdrInterval = 30/30 = 1`，消除第 15 帧冗余非 IDR I 帧，保持原厂 CBR `0x03eec57c = 0`；冷启动与 dashcam/TF 刷机仍保持原厂 `15` 与 `60 Mbps`）。
  - 驱动与脚本：[src/h4cam/h4cam.c](../src/h4cam/h4cam.c) 将 4K `dwMaxBitRate` 上调至 `60 Mbps`（`h4cam.ko` `8ebf1459…`）；`-r14` 诊断脚本用于摸顶 30/45/60 Mbps，最终正式版 **`-r15`**（`build/card-unified-20261213-r15/` 与 `build/card-diag-unified-20261213-r15/`）将**默认码率定档为 30 Mbps（`CSI 0x43=78`）**并仅放行稳态档位 `8/16/24/30`（非法或超物理上限自动回退 30 Mbps）。
- **离线验证与产物**：
  - 反汇编复核 `build/rtos4k/stream.elf`（`1,468 B` ≤ `2,040 B` 槽位，SHA256 `a60d8fa6e1ce7f726a1277022ba4c1a0bf26f4ac7807803d695b022519d1c8f9`）；
  - 统一固件 `build/firmware-unified-20261213-gop30-br60/`：`camera_firmware.bin` SHA256 `a63e5845c9315d139cda4868be3e170d1ecdd6fa615042f6c6f51d25db056e90`、`camera_loaders.bin` `d98d52b1…`、`hd4_update.txt` `8954f40f…`（`tf_card_update_safe: true`，**已实机 TF 卡刷入并通过，相机自动清理 `UPDATE/`**）；
  - 4 项 C ASan/UBSan、22 项 Python 单测（含 `-r15` 默认 30 Mbps 与超上限回退校验）、全部 Shell 语法及 `verify_build.py` **全绿通过**。
- **实机验证结果（2026-12-13）**：
  - **30 Mbps + `N=30` GOP 端到端通过（与 `N=15` 直接 A/B 对比）**：
    - 相机侧（`build/logs/r14-30m-gop30-boot/camera-diag.log`）：`CSI 0x43=78 → 0x4d=13387 ok`，70 s 接收 **`2,100` 帧（`250 MB`）**，稳态 **`29.92–30.04 fps / 29.89–30.04 Mbps`**，**`dropped=0, ipc_gaps=0, enobufs=0`**；
    - USB 2.0 Bulk 采集与硬解（`build/capture/uvc-4k-30m-gop30-r14.h264`，`52.25 MB`）：15.0 s 实抓 **`436` 完整帧**，连续 14 个 GOP 严格全为 `30` 帧，Apple VideoToolbox **`436/436` 完整帧（`3840x2160`）零报错硬解**；
    - 逐帧分布对比同码率 30M `N=15`（`uvc-4k-30m-r13.h264`）：第 0 帧 IDR 均值 `514 KB → 617 KB`（**+20.0%**）、第 15 帧 `528 KB` 冗余非 IDR I 帧彻底消除变为 **`107 KB`** 普通 P 帧、其余 P 帧均值 `~93 KB → ~105 KB`（**+13–14%**，最低 `67.2 → 86.6 KB`）、非 IDR 单帧最大峰值 `654.7 KB → 169.3 KB`（**-74%**）；会话后检卡零 `h4-diag.log`、零视频写卡。
  - **60 Mbps 与 45 Mbps 摸顶测试 → 精准测出硬件物理上限 `38.38 Mbps`（H23）**：
    - **60 Mbps**（`build/logs/r14-60m-gop30-boot/camera-diag.log`）：未过热（`/gp/gpControl/status` `status[6]=0`），开流约 `12.3 s` 后因积压撑爆 RTOS 编码缓冲停流（`no stream`）；
    - **45 Mbps**（`build/logs/r14-45m-gop30-boot/camera-diag.log`）：`dropped=0, ipc_gaps=0, enobufs=0`，但连续 300 帧（53 MB）耗时 `11.70 s` = **`25.64 fps / 38.38 Mbps`**，净积压 `~6.6 Mbps` 约 `32.7 s` 后触发 `status[43]=32` 停流；
    - 结论：单核 ARM Linux 3.8 + RTOS TS/RPMSG 排空极限为 **`38.38 Mbps`**（~3,650 包/秒），**`30 Mbps + N=30 GOP`** 留有 ~22% 余量为最优甜点档，已于 **`-r15`** 设为默认。
  - **Windows 11 26H2 + OBS Studio 33.0.3（30 Mbps + `N=30`，`-r15` 正式卡）带电池与纯 USB 无电池长稳实测通过（2026-12-13）**：
    - **第 1 轮（带电池）**：DirectShow 15s 抓流 `56,394,348 B`（**`30.08 Mbps`**，422/422 帧 `3840x2160 High@5.1`，`DECODE_ERRORS=0`，实景 4K 抽帧 `build/logs/g4_win_30m_frame.jpg`）；OBS Studio 33.0.3（`GoPro4K` + NVDEC）连续运行 `17:40:07 → 18:02:29`（~22 分钟，**`39,120` 渲染帧**），稳态 **`29.970 fps`**，开流首 0.6s 锁首 IDR 后全程 `0` 新增解码错，跳过帧 `19/39,120`（桌面息屏/最小化瞬态），日志 `build/logs/win11-obs-30m-gop30-battery-20261213.log` / `win11-obs-30m-gop30-battery-obs-20261213.txt`。
    - **第 2 轮（拔出电池，纯 USB 供电）**：主机 USB 直接供电自动开机并免驱枚举 `Status: OK`；DirectShow 15s 抓流 `56,250,733 B`（**`30.00 Mbps`**，421/421 帧，`DECODE_ERRORS=0`）；OBS Studio 33.0.3 连续运行 `18:13:50 → 18:37:32`（~24 分钟，23 个 1 分钟采样，**`42,633` 渲染帧**），全程 23/23 采样均为精确 **`29.970 fps`**、**`skipped = 0 / 42,633`（0.000%）**、`0` 新增解码错、`render = 1.21–1.92 ms`、`cpu = 1.84–2.10%`、`mem = 221–280 MB`（无泄漏），全程无掉压重启、无热保护断流、零 SD 写入，日志 `build/logs/win11-obs-30m-gop30-nobat-20261213.log` / `win11-obs-30m-gop30-nobat-obs-20261213.txt`。

## 可选后续验证项

- Linux 6.x `uvcvideo` 抽检、双模式 20 次电源循环 / 2 小时热稳耐久及 5 分钟循环录像跨窗覆盖验证。

---

# 实机验证 + 评审 P0 加固记录（2026-12-12 续）

## 阶段 1（N1）实机通过记录

- **刷入包**：`build/firmware-unified-20261212/UPDATE/`（实卡 3/3 SHA256 核对：`camera_firmware.bin` `372a6d51…`、`camera_loaders.bin` `d98d52b1…`、`hd4_update.txt` `8954f40f…`；`dot_clean` 清理全部 `._*`）。
- **已实机通过项**：
  1. 首次从原厂 `v05.00.00` 刷入统一固件成功，自动重启；取卡确认相机自动清理 `UPDATE/`、`mdb.db` 正常写入（5120 B）、`MISC/version.txt` 正常写入（`HD4.02.05.00.00`）。
  2. 正常开机拍照 + 机内「删除全部」通过，无 SD 错误。
  3. 关机状态下插 USB1 自动开机进入完整相机界面通过（**插卡与未插卡两种情况均实测通过**）。
  4. **在已运行的统一固件上执行二次 TF 卡刷机成功**，彻底证实旧版 TF 卡更新锁死问题已解决。

## 采纳 `PROJECT_REVIEW_20261212.md` P0 加固后的离线校验（`-r2` 卡包，未改固件）

- **重编用户态工具**（Docker `hero4-build`）：
  - `build/tools/h4csi`（SHA256 `20511294…`）：新增 `check-num <key> <u32>` 严格 4 字节整数核对；
  - `build/tools/h4dash`（SHA256 `b7309b4a…`）：纯电池手动录像不误停（`!seen_power`）、USB 下手动按停尊重至手动重启或 ≥3 秒断电、`monotonic()` 移至 `sample()` 后、开录前复核 `sub_mode==3`、`--prepare-webcam` 仅在确实停录且未武装时 `sync()`；
  - `build/tools/h4uvc`（SHA256 `d4d06a96…`）：`--4k` 强制要求 `/tmp/hero4-fw-unified`、`/tmp/hero4-4k-no-sd`、`H4CSI` 可执行且 `check-num 0x4d 13387` 返回 0。
- **脚本与打包加固**：`sdcard/h4.sh` 与 `sdcard-diag/h4.sh` 严格字节长度校验 `hero4-mode`（拒绝多余空行/CRLF/BOM/空格），`sdcard-diag/h4.sh` 默认 `LOG=/tmp/hero4-diag.log` 仅精确确认 `dashcam` 且无武装/武装中标记后才写卡根；`webcam.sh` 要求统一标记、检查 `wait 30` / 武装前 `--prepare-webcam` / `h4cam.ko` 退出码并引入 `/tmp/hero4-4k-arming`；`make_test_bundle.py` 强制统一安全清单校验；`uvc_raw_macos.py` 按 `GET_CUR(PROBE)` 协商值发送 `COMMIT` 且默认 `--max-frame 2 MiB`。
- **自动化验证**：`bash scripts/run_checks.sh firmware/UPDATE.zip` 全绿（3 组 C ASan/UBSan + **24/24** Python 单测 + 全部 `bash -n`/`sh -n` + `verify_build.py` 零缺失符号/零错误 vermagic）；新卡包 `build/card-unified-20261212-r2/` 与 `build/card-diag-unified-20261212-r2/` 构建完成。
