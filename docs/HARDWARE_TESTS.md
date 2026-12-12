# 实机测试与恢复（2026-12-12 统一 TF-安全双模式基线）

> **当前实机基线（2026-12-12 更新）**：
> - ✅ 无卡 USB 底层救砖与原厂 `v05.00.00` 恢复（2026-12-11 实机通过，3 分钟可复现，见 [`USB_RECOVERY_GUIDE.md`](USB_RECOVERY_GUIDE.md)）
> - ✅ **统一 TF-安全双模式固件**（`build/firmware-unified-20261212/`）：刷机、原厂拍照/删除、二次 TF 刷机与插卡/无卡 USB1 自动开机全部实机通过（2026-12-12）。
> - ✅ **需求 1（`dashcam` 行车记录）**：`-r4` 硬件 VBUS 检测实机通过（纯电池零干扰、USB 自动 20 分钟循环录像、手动停录尊重、断电 3.35s 停录封包 + 2.10s 安全关机，证据 `build/logs/h4-diag-dashcam-20261212-r4-pass.log`）。
> - ✅ **需求 2（`webcam` 4K 零写卡摄像头 A1–A5 + `-r8`）**：macOS A1–A4 与 Windows 11 Build 26100 系统自带 `usbvideo.inf` 免驱枚举、60 秒（1800 帧 / 8.00 Mbps / 0 错）、**10 分钟 A5 稳态（17,985 帧 / 29.975 fps / 7.99 Mbps / 0 错，`win11-a5-10min-20261212.log`）**、**10/10 连续开关流与挂起恢复零卡死（`win11-reopen-10x-r8-20261212.log`）**、纯电池开机零干扰以及拔 USB 线 3 秒自动关机全部实机通过。
> - ⬜ 可选后续：Windows OBS Studio 界面体验、Linux `uvcvideo` 抽检与 2 小时耐久验收。

本工程不会自动写入 SD 卡或相机；固件更新目录（`UPDATE/`）与运行卡目录分开放置。

---

## 1. 开始前

1. 确认真实型号 HERO4 Black / HD4.02、当前处于干净原厂 `v05.00.00`，电池充分充电。
2. 使用专用测试 SD 卡，先备份卡内文件与用户设置。保留一张原厂 `v05.00.00` `UPDATE/` 卡备用。
3. 刷机前在终端清理 macOS AppleDouble（`dot_clean -m /Volumes/<VOL>/UPDATE`）并逐文件核对卡上 `UPDATE/` 三个文件的 SHA256 与 `build/firmware-unified-20261212/patch-manifest.json` 3/3 一致。
4. 审阅 [`TF_UPDATE_FAILURE_ROOT_CAUSE.md`](TF_UPDATE_FAILURE_ROOT_CAUSE.md) 与 [`REVERSE_ENGINEERING.md`](REVERSE_ENGINEERING.md)。如遇刷机或写卡异常，已有经实机验证的 3 分钟级 USB 底层救砖路径（[`USB_RECOVERY_GUIDE.md`](USB_RECOVERY_GUIDE.md)）。

---

## 2. 分阶段验收表

按 N1 → N2 → N3 顺序推进；每次改卡前必须正常关机：

| 阶段 | 项目 | 操作 / 通过标准 | 当前状态 |
|---|---|---|---|
| 基线 | 原厂 USB 救砖与 TF 升级通道 | 2026-12-11 USB 线刷恢复 `v03.00.00` 后经 TF 卡升回 `v05.00.00` | ✅ 已通过（2026-12-11） |
| 基线 | 旧版 USB1 自动唤醒 | 2026-10-16 `usb-wake` 固件带电池关机插 USB 自动开机 | ✅ 已通过（2026-10-16） |
| N1 | **统一固件刷入** | 刷入 `build/firmware-unified-20261212/UPDATE/`，完成重启进完整界面 | ✅ 已通过（2026-12-12） |
| N1 | **刷后 TF 卡再刷/回滚安全** | 在统一固件下拍照/机内删除正常，且再放入 `UPDATE/` 可正常触发双箭头更新（验证不再锁死 TF 刷机） | ✅ 已通过（2026-12-12） |
| N1 | 统一固件 USB1 来电唤醒 | 带电池关机后只插通电 USB 线（充电器/主机），不按键自动开机；无卡/无 `hero4-mode` 时不启自定义服务 | ✅ 已通过（2026-12-12，插卡与无卡均测通） |
| N2 | 缺失 / 错误配置 | 拷入 `h4.sh` 与 `h4/`、不放 `hero4-mode` 或放非法内容 → 不启动自定义服务，可正常手动操作 | ✅ 已通过（离线+N1 实机） |
| N2 | **电池手动开机防误关机** | `hero4-mode=dashcam`，仅用电池按键开机（不插 USB）→ 保持待机与手动录像零干预 | ✅ 已通过（2026-12-12） |
| N2 | **行车自动启动** | `hero4-mode=dashcam`，关机后插 USB 通电（装电池）→ 自动开机、退出原厂 USB 模式、进入循环录像（现默认 5 分钟 `setting 6=1`）并自动开录，尊重手动按停 | ✅ 已通过（2026-12-12，`-r4` 实测 20m；`-r9` 改 5m） |
| N2 | **断电 3 秒停录与安全关机** | 录像中拔 USB 电源 → 持续 ≥3 秒停录，等编码/忙碌空闲 ≥2 秒同步并清 `CSI 0x43=0` 后自动关机；最后一段 MP4 完整可播 | ✅ 已通过（2026-12-12，3.35s 停录 + 2.10s 关机） |
| N2 | 供电抖动 / 收尾来电恢复 / 跨 5 分钟循环覆盖 | <3 秒失电不停录；收尾恢复供电取消关机；连续录像 >5 分钟跨窗覆盖 | ⬜ 可选加测（单元测试全绿） |
| N3 | **4K 运行时武装握手（A1）** | `hero4-mode=webcam`，`CSI 0x43=75 → 0x4d=13387` 精确武装并读回 `mode=0 ntsc=0 res=1 fps=8 fov=0` | ✅ 已通过（2026-12-12） |
| N3 | **4K UVC 描述符与真 4K 取流（A2/A3）** | 单帧 3840×2160 @29.97 H.264 8 Mbps；macOS 与 Windows 11 原生 `usbvideo.inf` 免驱抓流解码验证 | ✅ 已通过（2026-12-12，macOS + Win11 60s 1800 帧 0 错） |
| N3 | **4K 全程零 SD 写入（A4）** | 统一固件 `webcam` 模式下 4K 会话全程不生成 `h4-diag.log` 或任何视频文件 | ✅ 会话文件级通过（2026-12-12） |
| N3 | **4K 10 分钟连续稳态（A5）** | Windows 11 免驱连续 600s 抓取 17,985 帧（29.975 fps / 7.99 Mbps / 571.71 MiB），全量解码 0 报错 | ✅ 已通过（2026-12-12，`win11-a5-10min-20261212.log`） |
| N3 | **Windows 关闭/重开 + 拔线 3s 自动关机 + 纯电池零干扰（`-r8`）** | 更新为 `-r8` 卡包，验证连续 10 次关闭/重开零卡死、4K 模式下拔 USB 线 3 秒自动关机、纯电池手动开机保持原厂不锁写卡 | ✅ 已全部通过（2026-12-12，`win11-reopen-10x-r8-20261212.log`） |
| 耐久 | OBS 界面 / Linux `uvcvideo` / 2 小时热稳 | OBS 实时预览、Linux 6.x `uvcvideo`、每模式 20 次循环 & 2 小时运行 | ⬜ 可选后续验收 |

> 注意：`h4dash` 以 `status["8"] == 0 && status["10"] == 0` 连续 2 秒作为 RTOS 封包收尾代理信号，`sync()` 本身不证明 MP4 尾部已完整写入。N2 验收必须把最后一段 MP4 拷至电脑用播放器与 `ffprobe` 验证时长、结尾和可解码性。

---

## 3. 主机端验收命令

### macOS（开发机）
- 拉取相机纯内存日志（4K `webcam` 零写卡通道）：
  ```sh
  .venv/bin/python scripts/fetch_camera_log_macos.py --host 169.254.77.1 --all --out build/logs/<日期>
  ```
- 查看 UVC 描述符（免 root）：
  ```sh
  .venv/bin/python scripts/uvc_raw_macos.py info
  ```
- 用户态抓取 4K H.264 码流（需 `sudo` 绕过 macOS AVFoundation）并用 `ffprobe` 校验：
  ```sh
  sudo .venv/bin/python scripts/uvc_raw_macos.py stream --frame 1 --max-frame 2097152 --seconds 10 --out build/capture/uvc-4k.h264
  ffprobe -v error -count_frames -select_streams v:0 \
    -show_entries stream=codec_name,profile,level,width,height,r_frame_rate,nb_read_frames \
    -of default=noprint_wrappers=1 build/capture/uvc-4k.h264
  ```

### Linux 主机（目标：Linux 6.x + `uvcvideo` + OBS）
```sh
lsusb
lsusb -v -d 1d6b:0104
v4l2-ctl --list-devices
v4l2-ctl --device /dev/videoX --list-formats-ext
```
确认原生 `uvcvideo` 接管视频接口、单帧 H.264 3840×2160 @29.97，OBS 标准视频采集设备源看到真实活动画面并保存 ≥60 秒样本，测试启停/拔插/休眠恢复。CDC ECM 可用不等于 UVC 成功。

### Windows 主机（目标：Windows 11 + OBS）
用设备管理器/USBView 检查 UVC 接口与 `usbvideo.sys`，保存描述符、设备状态与驱动信息；OBS 使用标准“视频采集设备”录制 ≥60 秒活动画面，不安装私有摄像头驱动替代免驱验收。

---

## 4. 恢复路径

1. **仅停用自定义服务**：正常关机 → 删除卡根目录 `hero4-mode`（或一并删 `h4.sh`、`h4/`）→ 下次开机即回归原厂界面（不会还原 USB1 自动开机补丁）。
2. **TF 卡还原原厂固件**：因统一固件开机默认 `g_4k_mode == 0` 且 `sd_script.sh` 避让 `UPDATE/`，直接放入官方原厂 `v05.00.00` `UPDATE/` 目录即可走原厂流程还原。
3. **兜底 USB 底层救砖（不依赖 TF 卡）**：若任何实验导致无法正常开机或 TF 卡刷机异常，按 [`USB_RECOVERY_GUIDE.md`](USB_RECOVERY_GUIDE.md) 通过 Windows 11 主板后置 USB 口 3–5 分钟恢复原厂。
