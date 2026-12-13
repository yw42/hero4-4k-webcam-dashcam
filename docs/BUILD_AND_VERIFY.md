# 构建、校验与上机操作手册

> 目标：任何人（或 AI）读完这一份就能从源码重建全部产物，并在不接触相机的前提下自证产物正确。
> 仓库根目录执行所有命令。产物一律进 `build/`。

---

## 0. 前置条件

| 项 | 要求 | 检查命令 |
|---|---|---|
| Docker | 可用，支持 `--platform linux/amd64` | `docker version` |
| 构建镜像 | `hero4-build` | `docker images hero4-build` |
| 内核树卷 | `hero4-rea-linux`（内核 `f30fd5b`） | `docker run --rm -v hero4-rea-linux:/work hero4-build sh -c 'ls /work/linux/Makefile'` |
| Python venv | `.venv`（3.10.11，含 `pyelftools`、`pyusb`、`libusb-package`） | `.venv/bin/python -V` |
| 原厂固件 | `firmware/v05.00.00/`（解包结果） | `ls firmware/v05.00.00/camera_firmware.bin` |

首次准备（若卷或镜像缺失）：

```sh
bash scripts/build_all.sh      # 建镜像、建卷、拉内核树、构建全部模块与工具
```

> `scripts/build_all.sh` 统一使用 `hero4-rea-linux` 卷（固定内核提交 `f30fd5b`），各单步脚本注释现已与之一致。

---

## 1. 构建（容器内交叉编译）

统一格式，六条单步命令各自独立（全量一键构建用 `bash scripts/build_all.sh`）：

```sh
# 通用 USB gadget 内核模块（需要内核树卷）
docker run --rm --platform linux/amd64 -v hero4-rea-linux:/work -v "$PWD":/repo hero4-build /repo/scripts/build_modules.sh

# UVC gadget 模块 h4cam.ko（同时产出 videodev.ko）
docker run --rm --platform linux/amd64 -v hero4-rea-linux:/work -v "$PWD":/repo hero4-build /repo/scripts/build_h4cam.sh

# UDC 驱动 + 平台设备模块（ambarella_udc_h4.ko、h4_udc_dev.ko）
docker run --rm --platform linux/amd64 -v hero4-rea-linux:/work -v "$PWD":/repo hero4-build /repo/scripts/build_udc.sh

# 相机侧用户态工具 h4csi + h4dash（链接相机自带 libcsi.so + librt.so.1，需要 rootfs-safe）
docker run --rm --platform linux/amd64 -v "$PWD":/repo hero4-build /repo/scripts/build_tools.sh

# 相机侧 UVC 主程序 h4uvc（只挂仓库即可）
docker run --rm --platform linux/amd64 -v "$PWD":/repo hero4-build /repo/scripts/build_h4uvc.sh

# RTOS 运行时门控双模式 ARM payload（产出 build/rtos4k/stream.{elf,bin}；打统一固件前必先构建）
docker run --rm --platform linux/amd64 -v "$PWD":/repo hero4-build /repo/scripts/build_rtos4k.sh
```

产物：`build/modules/*.ko`、`build/tools/{h4csi,h4dash,h4uvc}`、`build/rtos4k/stream.{elf,bin}`。

**每次改完相机侧代码都必须重新跑第 2 节。** 组卡脚本会读 `build/module-check.json`，校验不过就拒绝组卡。

---

## 2. 校验（离线，必做）

```sh
.venv/bin/python scripts/verify_build.py
```

通过标准（三项都必须为空）：

```sh
.venv/bin/python -c "
import json; d=json.load(open('build/module-check.json'))
print('missing:', d['missing_symbols'])
print('wrong_vermagic:', d['wrong_vermagic'])
print('unresolved_user:', d['unresolved_user_symbols'])
"
```

它会比对：内核导出符号、模块依赖顺序、vermagic、glibc 版本、用户态未解析符号，并把结果写进
`build/module-check.json`（含每个产物的 SHA256）。

---

## 3. 测试

### 3.1 快速（不需要原厂 zip）

```sh
.venv/bin/python -m unittest tests/test_dispatch.py -v   # 7 项：缺失配置、模式互斥、重复挂载、UPDATE/ 避让、统一双模式与零写卡日志、4K 武装握手与 fail-closed
for f in sdcard/h4.sh sdcard/h4/*.sh sdcard-diag/h4.sh sdcard-diag/h4/*.sh; do sh -n "$f" || echo "FAIL $f"; done
```

### 3.2 完整（需要原厂 UPDATE.zip）

```sh
bash scripts/run_checks.sh /path/to/stock-UPDATE.zip
```

包含：`dashcam_test`、`rtos4k_test`、`uvc_video_test`、`gp_ipc_test`（四个 C 测试，开 ASan/UBSan）、
`unittest discover`、全部 shell 语法检查、`verify_build.py`。

> 原厂 zip **不在仓库内**；`patch-manifest.json` 记录的 `input_zip_sha256` 是
> `e61ef955257ec7aa290170fe9e8f7ba274ffdb07a3d750496782c4e0dd944f79`，重新打补丁前先用它核对。
>
> 本地沙箱曾出现 `/tmp` 下 `rmdir` 被拦截，导致 `test_dispatch` 假失败；锁已改用 `rm -rf` 清理。

---

## 4. 组卡

```sh
# 发布卡（无 SD 写入，验收用）
python3 scripts/assemble_card.py build/card-<新名>

# 诊断卡（把执行过程写进卡根 h4-diag.log）
python3 scripts/make_diag_card.py build/card-diag-<新名>
```

4K 码率档位：`-r15` 默认 **30 Mbps**（`CSI 0x43=78`，要求 `-br16` 或 `-gop30-br60` 固件）；卡根可放 `hero4-bitrate`（内容精确为 `8`/`16`/`24`/`30`，可带单个 LF），缺失、非法或超物理上限（`38.38 Mbps`，H23）均回退 **30 Mbps**（使用最早版 `firmware-unified-20261212` 固件时请在卡根放 `hero4-bitrate=8`）。

规则：

- **目标目录必须不存在**，脚本拒绝覆盖。永远用新名字，不要就地改旧卡包。
- `sdcard/` 是唯一源，`build/card-*` 是快照。上机前当场重建，不要发旧快照。
- 组卡时会校验 7 个 `.ko` 与 `build/modules/` 逐字节一致。
- 生成后自检：

```sh
shasum -a 256 build/card-<新名>/h4/h4uvc build/modules/h4cam.ko
diff sdcard/h4.sh build/card-<新名>/h4.sh && echo "脚本一致"
```

---

## 5. 固件补丁

> 先运行 `bash scripts/build_all.sh`（至少运行 `build_rtos4k.sh`）产出 `build/rtos4k/stream.elf`，再执行下面的默认统一固件打包。

```sh
# 统一 TF-安全双模式固件（默认，推荐：USB1 自动开机 + TF 刷机安全 + dashcam + 运行时武装 4K 零写卡）
.venv/bin/python scripts/patch_firmware.py firmware/UPDATE.zip build/firmware-<新名>

# 仅 USB1 来电正常开机 + UPDATE/ 避让（不含 4K RTOS payload，用于极简二分排查）
.venv/bin/python scripts/patch_firmware.py firmware/UPDATE.zip build/firmware-<新名> --usb-wake-only
```

> ⚠️ 旧版 `--no-sd-write` 与旧 `--webcam-4k` 因在开机时无条件拦截全部 5 个 SD 写/擦除入口，会破坏 TF 卡刷机与 `dashcam`（见 [`docs/TF_UPDATE_FAILURE_ROOT_CAUSE.md`](TF_UPDATE_FAILURE_ROOT_CAUSE.md)），现已在脚本中移除并报错拦截。

产物结构：

```
build/firmware-<新名>/
  UPDATE/camera_firmware.bin   # 补丁后的 RTOS 镜像
  UPDATE/camera_loaders.bin    # 原样
  UPDATE/hd4_update.txt        # 原样
  patch-manifest.json          # members SHA256、分区/全局 CRC、changed_ranges、hardware_validation
```

**刷机前必做**：

```sh
.venv/bin/python - <<'PY'
import hashlib, json, pathlib
pkg = pathlib.Path('build/firmware-<新名>')
exp = json.loads((pkg/'patch-manifest.json').read_text())['members']
for name, want in exp.items():
    got = hashlib.sha256((pkg/'UPDATE'/name).read_bytes()).hexdigest()
    print('%-22s %s' % (name, 'OK' if got == want else 'MISMATCH'))
PY
```

`patch_firmware.py` 自己也会在写出前用整幅镜像的 SHA256 自校验，不符就拒绝产出；但**卡上那一份仍要重算**，
因为复制过程会出错（已遇到过一次写入被截断）。

---

## 6. 写 SD 卡（macOS）

### 6.1 关键陷阱：AppleDouble

在这类 FAT32 卡上，**从 macOS 写入的任何文件都会带出一个 `._<name>` 附加文件**——连 `printf > file` 都一样。
GoPro 的更新器会枚举 `UPDATE/`，遇到非预期条目可能直接判包无效。

写卡后必须由**用户在终端**清理（sandbox 无法删除 `/Volumes` 下的文件）：

```sh
dot_clean -m /Volumes/<VOL>/UPDATE
rm -f /Volumes/<VOL>/._UPDATE
```

不要对整个卷跑 `dot_clean -m /Volumes/<VOL>`：会因 `.Trashes` 受 TCC 保护而报
`Failed trying to change dir to .Trashes`。

### 6.2 空间

`df -h /Volumes/<VOL>` 先看一眼。macOS 会把删除的文件放进 `.Trashes`（`drwx------`，工具读不到），
卡"看起来空"但实际写满。遇到复制反复被截断，让用户在 Finder 里清空废纸篓。

### 6.3 拷贝与弹出

```sh
V=/Volumes/<VOL>
rm -rf "$V/UPDATE"; mkdir -p "$V/UPDATE"
cp build/firmware-<新名>/UPDATE/* "$V/UPDATE/"
sync
shasum -a 256 "$V/UPDATE"/*        # 逐个核对
diskutil eject "$V"
```

---

## 7. 打包给别人

```sh
python3 scripts/make_test_bundle.py build/bundle-<YYYYMMDD>
```

产出目录 + `.tar.gz` + `.zip`，内含：`README-FIRST.md`（即 `docs/REMOTE_TEST_RUNBOOK.md`）、
`SHA256SUMS.txt`、`bundle-manifest.json`、`firmware/UPDATE/`、`card/`、`card-diag/`、`examples/`、`host/`。

自检：

```sh
cd build/bundle-<日期> && shasum -a 256 -c SHA256SUMS.txt | grep -c OK
```

---

## 8. 主机侧观测（macOS）

### 8.1 列描述符（不需要 root，不占用接口）

```sh
.venv/bin/python scripts/uvc_raw_macos.py info
```

期望看到：`1d6b:0104`、4 个接口、1 个 frame-based H.264 格式（GUID `H264`）、两个 frame 尺寸。

### 8.2 取流（需要 root）

```sh
sudo .venv/bin/python scripts/uvc_raw_macos.py stream --seconds 10 --out build/capture/uvc-<tag>.h264
```

- 非 root 会在 `claim_interface(3)` 报 `Access denied`（`UVCAssistant.systemextension` 占着 VS 接口）。
- **运行失败后设备会从 libusb 视野里消失**（ioreg 仍在），需拔插 USB 线恢复，不必重启相机。
- 取流成功后分析：

```sh
ffprobe -v error -count_frames -select_streams v:0 \
  -show_entries stream=codec_name,profile,level,width,height,r_frame_rate,nb_read_frames \
  -of default=noprint_wrappers=1 build/capture/uvc-<tag>.h264
```

### 8.3 USB 枚举时间线

```sh
.venv/bin/python scripts/usb_watch_macos.py -i 0.4 -o build/logs/usb-watch-<日期>.log
```

### 8.4 从相机取日志（仅 4K 固件下有效）

```sh
.venv/bin/python scripts/fetch_camera_log_macos.py --host 169.254.77.1 --all --out build/logs/<日期>
```

前提：`h4uvc` 已起日志服务（`h4uvc.c` 会打印 `log server on :2324`），且主机侧 `usb0`
对端已拿到 `169.254.x.x` 地址。取不到时先 `ifconfig` 看有没有链路本地地址。

---

## 9. 上机流程（一次完整轮次）

```sh
1. 组卡：   .venv/bin/python scripts/make_diag_card.py build/card-diag-<n>
2. 写卡：   cp -R build/card-diag-<n>/h4 build/card-diag-<n>/h4.sh → /Volumes/<VOL>/
            printf 'dashcam\n' > /Volumes/<VOL>/hero4-mode   # 或 printf 'webcam\n' > ...
3. 校验：   逐文件 SHA256 对比 build/card-diag-<n>/h4-diag-manifest.json
4. 弹卡：   diskutil eject /Volumes/<VOL>
5. 上机：   dashcam 可直接插 USB 通电测试自动开机录卡，拔电 3 秒后安全关机取卡读 h4-diag.log；
            4K webcam 直连主机口，统一固件下日志严格留在内存 /tmp/hero4-diag.log（不写卡）
6. 观测：   webcam 模式下运行 usb_watch 看枚举；fetch_camera_log_macos.py --host 169.254.77.1 --all 拉 /diag /log /udc；
            sudo .venv/bin/python scripts/uvc_raw_macos.py stream --frame 1 --max-frame 2097152 --seconds 10 --out build/capture/uvc-4k.h264
7. 收尾：   拔线 → 正常关机（不要拔电池）→ 核对日志并存入 build/logs/
```

判定一律以**相机侧日志**为准；主机侧工具只用于证明"主机确实发了请求"。

---

## 10. 常见失败与处置

| 现象 | 原因 | 处置 |
|---|---|---|
| `verify_build.py` 报缺失符号 | 模块编译顺序或内核树不对 | 确认使用的是 `hero4-rea-linux` 卷与 `f30fd5b` |
| `assemble_card.py` 报 `destination exists` | 目标目录已存在 | 换新名字，别删旧包 |
| `assemble_card.py` 报 `build verification failed` | `module-check.json` 里有错误 | 先修 `verify_build.py` |
| 取流 `Access denied` | 没用 root | `sudo` 重跑 |
| 取流后设备消失 | seize 打断 Apple 驱动状态 | 拔插 USB 线 |
| `h4csi: gpMbox_txopen ENOENT` + assert | 旧版在 gpNet 未就绪时直调 `libcsi.so` | 新版 `h4csi`/`h4dash` 已内置 `/to_gpnet` 非阻塞 `mq_open` 探活与 `h4csi wait 30` |
| 卡上复制被截断 | 卡空间不足（`.Trashes` 占满） | Finder 清空废纸篓 |
| 相机提示「摄像机更新失败」且立即发生 | 旧版开机无条件 SD 写门锁死 `fwsm.c` 空间检查与 `PrFILE2` 挂载 | 改用统一双模式固件 `build/firmware-unified-20261212/`；若已刷入旧禁写包则按 [`USB_RECOVERY_GUIDE.md`](USB_RECOVERY_GUIDE.md) 用 USB 线救回 |
