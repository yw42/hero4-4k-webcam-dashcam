# 实机调试记录与交接（USB webcam 链路）

> **2026-12-12 勘误与状态更新**：本文件第 2–9 节忠实保留 2026-10-16 至 2026-10-20 的历史实机调试流水账与日志证据。
> - **最新代码/固件状态请以 [`AGENTS.md`](../AGENTS.md)、[`AI_HANDOFF.md`](AI_HANDOFF.md) 和 [`TF_UPDATE_FAILURE_ROOT_CAUSE.md`](TF_UPDATE_FAILURE_ROOT_CAUSE.md) 为准。**
> - **重要勘误（推翻原 §1/§8 推断）**：2026-12-11 恢复前导出的在片 PTB 实证，此前锁死 TF 刷机的相机实际运行的是旧版 `--webcam-4k`（`PRI=0xf9b24f44 / RFS=0xea1f7e7e`），而非未刷入；现已重构为「统一 TF-安全双模式固件」（`build/firmware-unified-20261212/`），旧 `--no-sd-write`/`--webcam-4k` 已被废除，下文 §9 所列旧卡包及旧脚本哈希仅供历史对照。

面向接手本工程的人。记录 2026-10-16 首次实机刷机之后的调试过程、两处根因、修正方式与历史轮次证据。

建议阅读顺序：`README.md` → `docs/HARDWARE_TESTS.md`（验收标准）→ 本文件（调试与交接）→ `docs/USB_WAKE_TEST_TODO.md`（上机操作清单）。

本工程默认是离线原型；下文"实机"一律指真实 HERO4 Black（HD4.02）。

---

## 1. 状态速览

| 项目 | 状态 | 说明 |
|---|---|---|
| `usb-wake` 固件：USB1 来电正常开机 | ✅ 实机通过 | 2026-10-16。带电池关机后只插通电 USB 线、不按键即进入完整相机界面 |
| 原厂功能回归 | ✅ 通过 | 按键开机、手动录像回放、设置修改、电脑读卡均正常 |
| webcam 自定义服务启动 | ✅ 实机通过 | 2026-10-17。7 个模块装载成功、V4L2 `video0` 注册、UVC function 绑定、`h4uvc` 常驻；未插主机时为 `Enabled (h4cam: Disconnected)` |
| UVC 枚举 | ✅ 实机通过（2026-10-17 轮次 6） | 主机完成 `config #1: Camera + Ethernet` + `uvc_function_set_alt`，UDC 进入 `Configured`、high-speed。前提是插线时相机**不在**自己的 USB 模式（status 43 = 0） |
| UVC 取流 | ✅ 实机通过（2026-10-19，macOS 用户态直接驱动） | `SET_CUR(PROBE)`/`COMMIT` + bulk `ep85` 取流成功：10 秒 703 包 / 252 帧 / 9.6 MB，实测 **848×480、Main profile、level 3.0、约 25 fps、8.04 Mbps**，每约 8 帧一个 IDR |
| 取流规格与 UVC 描述符一致 | ❌ 不一致 | 描述符声明 1920×1080 / 1280×720 @29.97，实际是副编码器的 **848×480 @25**（详见 §8 轮次 8）；需对齐，否则主机会按错误尺寸解码 |
| 4K 主码流（新统一双模式） | ⬜ 未验证 | 已于 2026-12-12 重构为运行时武装统一固件 `build/firmware-unified-20261212/`（开机默认原厂读写，待实机验证；历史旧 `--webcam-4k` 实证曾刷入并导致 TF 锁死，见 `TF_UPDATE_FAILURE_ROOT_CAUSE.md`） |
| **SD 更新通道** | ✅ **已于 2026-12-11 恢复** | 经 Windows 实体机 USB 底层模式（`4255:0009`）+ 自建 USB 以太网恢复环境刷回原厂 `v03.00.00`（全 9 分区回读 SHA256 通过），验证拍照、机内删除正常，并经 TF 卡官方升级成功升回 `v05.00.00`；完整方法与六条避坑经验见 `docs/USB_RECOVERY_GUIDE.md` |
| 行车（dashcam）状态机 | ⬜ 未验证 | 2026-12-12 已修复 HTTP `{}\n` 校验、`/to_gpnet` 探活与电池开机防误关机，未在实机验证 |
| 4K 零写卡保护（运行时武装） | ⬜ 未验证 | 已并入统一双模式固件（`CSI 0x43=75 → 0x4d=13387`），旧开机全局禁写变体已废除 |
| 循环覆盖、断电 MP4 完整性、温度/丢帧、20 次循环、2 小时运行 | ⬜ 未验证 | — |

仍未验证的硬件项以 `docs/HARDWARE_TESTS.md` 的验收表为准。

---

## 2. 实机时间线（2026-10-16，本地时间）

| 时间 | 动作 | 结果 |
|---|---|---|
| 17:35 | 相机接 Mac，记录原厂身份 | `2672:000e` GoPro / StillImage |
| 17:37–17:41 | 刷入 `build/firmware-usb-wake/UPDATE/` | 成功。红灯闪 + 屏幕双箭头交替约 2 分钟 |
| 17:43 | USB 来电自动开机验收（充电器 + Mac） | 通过，未按任何键即进入完整界面 |
| 17:48–17:52 | 运行文件上卡、放入 `hero4-mode=webcam`、插 Mac | 未通过：仍枚举为原厂 `2672:000e`，无 UVC 设备 |
| 17:52–17:58 | 离线排查：钩子、文件名、编码、哈希 | 四项全部排除；制作诊断包 r1 |
| 17:59 | 诊断轮次 1 上机 | 相机侧日志留下两次会话（17:59:16、17:59:31） |
| 18:02–18:08 | 读取日志 | **根因 A：相机 rootfs 无 `mktemp`**。修正并组装 r2 |
| 18:12 | 诊断轮次 2 上机 | 日志推进到 CSI 调用后中断 |
| 18:16–18:20 | 读取日志 | **根因 B：`0x43` 被误用为启动门禁且早期调用阻塞**。修正并组装 r3 |
| 20:41 | 沉淀文档与可复现工具 | 本文件、`sdcard-diag/`、`scripts/make_diag_card.py` |

相机自身的时钟约等于主机本地时间，但时区标签显示为 UTC，比较时间戳时注意。

---

## 3. 相机侧平台事实（由实机日志确认）

- 内核：`Linux 3.8.0` PREEMPT，编译于 `gcc 4.7.3`，ARMv7。
- 内核命令行：`ubi.mtd=8 root=ubi0:linux rootfstype=ubifs console=ttyS2 nr_cpus=1 maxcpus=0`。
- 根文件系统只读挂载：`ubi0:linux / ubifs ro,relatime`。
- 关键挂载点：`/tmp` 为 tmpfs（rw）；SD 卡挂在 **`/tmp/fuse_d`**（`c:` / ambafs，rw）；另见 `/tmp/fuse_a`、`/tmp/fuse_b`、`/pref`。
- `/dev/video0` 为字符设备 `81:0`。
- 原厂 USB 身份 `2672:000e`；自定义 webcam 服务生效后应变为 `1d6b:0104`。

**相机侧可用的命令**（`command -v` 逐一确认）：
`sh`(`/bin/sh`)、`insmod`、`mkdir`、`rmdir`、`cp`、`chmod`、`seq`、`sleep`、`ifconfig`、`mknod`、`mount`、`umount`、`cat`、`ls`、`wc`、`od`、`tr`、`head`、`date`、`dirname`。

**不存在 `mktemp`**，也没有 `timeout`。任何对不存在命令的依赖都会让脚本静默退出——这是根因 A 的成因，写相机侧脚本前请先探测命令是否存在。

---

## 4. SD 挂载钩子

固件把原厂 ambafs 挂载脚本替换为：

```sh
if [ "$1" = "mount" ]; then
  mount | grep -q "$3 on $2 type $4" || mount -t $4 $3 $2
  [ -f $2/h4.sh ] && sh $2/h4.sh &
fi
if [ "$1" = "umount" ]; then umount $2; fi
```

- 调用方：`/usr/local/share/script/sd_script.sh mount /tmp/fuse_d c: ambafs`，因此 `$2` = `/tmp/fuse_d`。
- 脚本用 `sh` 调用，**不依赖可执行位**，SD 卡也不需要 exec 挂载选项。
- **钩子会重复触发**：实测同一启动内间隔 15 秒被调用两次，所以 `h4.sh` 用 `/tmp/hero4-mode.lock` 做单实例互斥，锁在 `/tmp`（RAM），每次开机自然失效。
- 生效条件：卡根目录存在**文件名精确**的 `hero4-mode`，内容精确为 `dashcam` 或 `webcam`。CRLF 换行、首尾空格、UTF-8 BOM、`.txt` 后缀都会导致静默不启动。

补丁本身可在镜像中静态确认：`build/firmware-usb-wake/UPDATE/camera_firmware.bin` 内可检出 `[ -f $2/h4.sh ] && sh $2/h4.sh &` 字符串。

---

## 5. 调试通道：把日志写到 SD 卡上

**问题**：相机侧日志在 `/tmp`，掉电即失；运行包不提供 shell，也不主动写卡。所以在 2026-10-16 之前，服务在相机内部发生了**完全不可观测**——只能看到"Mac 端没有出现 UVC 设备"。

**做法**：把 `h4.sh` 与 `h4/webcam.sh` 换成**逻辑完全相同、只是把执行过程追加到卡根目录 `h4-diag.log`** 的版本。日志随卡保存，掉电不丢。这是目前唯一的相机侧观测通道。

**怎么用**（可提交、可复现）：

```sh
# 在仓库根目录执行；目标目录必须不存在
python3 scripts/make_diag_card.py build/card-diag-new
# 卡根目录放入 hero4-mode（内容 webcam），把 card-diag-new/ 内容拷到卡上
# 装卡开机、等 3 分钟、正常关机、取卡回读 h4-diag.log
```

- `sdcard-diag/` 保存两个插桩脚本（`h4.sh`、`h4/webcam.sh`），随 git 提交。
- `scripts/make_diag_card.py` 复用 `assemble_card.py` 的布局与二进制，只替换这两个脚本，并生成 `h4-diag-manifest.json`（含全文件哈希与发布版脚本哈希，便于事后还原）。
- 诊断版相对发布版的差异只有两点：**写 `h4-diag.log`**，以及 **`webcam.sh` 去掉 `set -e`**（原版首个 `insmod` 失败会静默终止，看不到原因）。`h4/` 下 10 个二进制与发布版逐字节一致。
- `h4.sh` 会额外记录：工具可用性、`/proc/uptime`、`/proc/mounts`、每次 `h4csi` 调用的返回码与耗时、`get 9`/`get 0x43` 只读探针。
- `h4/webcam.sh` 会记录：每个 `insmod` 的返回码与内核报错、`/proc/modules`、`/sys/class/video4linux`、`dmesg` 尾部、UDC 平台设备、`/proc/ambarella/udc`、`/proc/interrupts` 中的 udc/usb 行、`ifconfig usb0` 现状、`h4uvc` 每次退出码与耗时。

**约束**：诊断版会向 SD 卡写入日志。仅用于 webcam / dashcam 的链路调试，**与 4K「不写卡」约束无关**，不要用在 4K 候选固件上。调试结束后换回 `sdcard/` 的发布版脚本并删除 `h4-diag.log`。

---

## 6. 已定位缺陷

### 6.1 根因 A：相机 rootfs 不含 `mktemp`

`h4.sh` 用 `R=$(mktemp -d /tmp/hero4-runtime.XXXXXX)` 建立 RAM 运行时目录，而相机上**没有 `mktemp`**，服务每次都在该行 `exit 1`，且不产生任何外部可见反馈。

轮次 1 日志证据：

```
cmd sh=[/bin/sh] mktemp=[] insmod=[/sbin/insmod] seq=[/usr/bin/seq] ...
mode=[webcam] char_count=6
mode 校验通过
锁创建成功
STOP: mktemp 失败
```

同一份日志也证明挂载钩子、`hero4-mode` 校验与互斥锁本身都正常（15 秒后二次挂载仍能成功取锁）。

**修正**：改为 `R=/tmp/hero4-runtime.$$` 加 `mkdir -p "$R"`。锁已经保证单实例，用 shell PID 足以避免重名。

### 6.2 根因 B：`0x43` 被误用为启动门禁

修正 A 之后，日志推进到 `chmod` 成功、ELF 头完好，然后**循环内一次"失败"记录都没有**，紧接着就是 `cleanup 完毕 awake=[]`。这说明首次 `h4csi set 0x43 1` 一直阻塞到相机断电，而不是快速失败——原实现假设它会立刻返回失败，于是重试 60 次。

三方证据一致表明这是**语义误读**：

| 依据 | 结论 |
|---|---|
| `docs/REVERSE_ENGINEERING.md` 键表 | `0x43` = **CSI_PREVENT_RTOS_DEEP_SLEEP**，即"抑制 RTOS 挂起"的标志 |
| `src/h4dash/h4dash.c` 关机分支 | `csi_set(0x43, 0)` 是**放行睡眠**；调用失败后才置回 1 保持清醒 |
| `upstream/hero4-webcam/sdcard/h4.sh` | 先 `sleep 15` → 装载模块 → `ifconfig` → **最后单次** `h4csi set 0x43 1`，从不作为门禁 |

即：`0x43` 不是"传感器唤醒/就绪"信号，而是防止 RTOS 在本服务运行期间挂起 Linux。把它当作启动前置条件并阻塞等待，是根因 B。

**修正**：

- `sdcard/h4.sh`：取消启动门禁；该调用改为**限时 8 秒、最多 2 次、失败非致命**，启动不再被它阻塞。
- `sdcard/h4/webcam.sh`：把调用移到**模块装载与 `ifconfig` 之后**限时重试 3 次，与上游顺序一致。
- `cleanup` 中的 `set 0x43 0`（放行睡眠）同样限时。

**限时调用的正确写法**（相机没有 `timeout`）：

```sh
csi_bounded() {
  "$R"/h4csi "$@" >> /tmp/hero4-csi.log 2>&1 &
  p=$!
  ( sleep 8; kill -9 "$p" 2>/dev/null ) &   # 看门狗
  w=$!
  wait "$p"                                  # 前台等待，兼取返回码
  rc=$?
  kill "$w" 2>/dev/null
  wait "$w" 2>/dev/null
  return $rc
}
```

**不要用 `kill -0` 轮询子进程**：未回收的子进程处于僵尸态，`kill -0` 依然成功，会永远判定"仍在运行"从而永远超时。必须用后台看门狗配合前台 `wait`。

### 6.3 附带发现：卡包二进制曾过期

`build/card-usb-wake/` 内的 `h4cam.ko`（`e0c09a5f…`）与 `h4uvc`（`1a37f24e…`）与 `build/module-check.json` 记录的当前构建（`5a326dc7…` / `b1ebbd87…`）不一致——该卡包是构建产物快照，没有随构建更新。同时它也不含 4K 分支的 `webcam.sh`（缺少 `h4cam.ko fourk=` 与 `h4uvc --4k`）。

**教训**：`sdcard/` 是脚本的唯一源码，`build/card-*/` 只是某一时刻的快照。改动后必须重新组装卡包：

```sh
python3 scripts/assemble_card.py build/card-<name>   # 目标目录必须不存在
```

该脚本会校验 `build/modules`、`build/tools` 与 `build/module-check.json` 的哈希一致，不一致直接报错。

---

## 7. 修正后的启动流程

`sdcard/h4.sh`（经挂载钩子调用）：

1. `CARD=$(cd "$(dirname "$0")" && pwd)`，缺 `hero4-mode` 或内容不合法则退出。
2. `webcam` 之外的模式在 4K 固件下被拒绝（`/tmp/hero4-4k-no-sd` 标记存在时 `dashcam` 退出）。
3. `mkdir /tmp/hero4-mode.lock` 取单实例锁，`trap cleanup EXIT`。
4. `R=/tmp/hero4-runtime.$$`；`cp -R "$CARD/h4/." "$R/"`；`chmod 755` 三个可执行文件。
5. **限时、非致命**地 `set 0x43 1`（不阻塞启动）。
6. 按模式分派：`dashcam` → `h4dash`；`webcam` → `H4HOME=$R sh "$R/webcam.sh"`。

`sdcard/h4/webcam.sh`：`sleep 15` → `h4dash --prepare-webcam` → 依次 `insmod` 6 个模块 → `insmod h4cam.ko fourk=<0|1>` → `mknod /dev/video0` → `ifconfig usb0 169.254.77.1` → **限时重试 3 次** `set 0x43 1` → `h4uvc` 重试循环（4K 时加 `--4k`）。

与上游顺序的对应关系：

| 步骤 | 上游 `upstream/hero4-webcam/sdcard/h4.sh` | 本工程 |
|---|---|---|
| 启动等待 | `sleep 15` | `webcam.sh` 内 `sleep 15` |
| 模块装载 | 逐个 `step insmod` | 逐个 `insmod` |
| 网络接口 | `ifconfig usb0 …` | 同 |
| `0x43` | 装载**之后**单次 | 装载**之后**限时重试 3 次 |
| 串流 | 后台 `uvc_run.sh` | `h4uvc` 前台重试循环 |

---

## 8. 实机轮次记录（轮次 3 → 7）

### 轮次 3 结果（诊断停点分析，2026-10-17）

两次会话都在 `h4dash 大小=` 之后**直接跳到 `cleanup 完毕`**，中间那段 CSI 探针的输出完全没有出现。三条推断：

1. **不是被信号杀掉**：`dash` 在 SIGTERM/SIGINT/SIGHUP 下都不执行 `EXIT trap`（本机实测），而日志里出现了 `cleanup 完毕`，说明脚本是正常走到某处并退出。
2. **不是文件截断**：两个会话用的脚本文件不同（长度与内容都不同），却停在同一逻辑位置，排除按字节截断。
3. **可疑构造**：停点之后紧接着是 `csi_try()`，函数体里用了 `$!`、后台子 shell 看门狗、`wait`、`$(( ))`。本机 `sh -n` 与 `dash -n` 都能通过，相机固件的 `sh` 更老；具体 token 未确证，v4 直接按最保守写法重写。

**一度误判的"未重启"问题（已纠正）**：`S02 uptime` 两次为 2925s 与 85865s，`R=/tmp/hero4-runtime.494` 两次相同，我起初据此判断"相机没有重启、操作方热插卡"。**这个判断是错的。** 这台相机的 Linux 侧不是冷启动，而是**从休眠镜像恢复**：快照在首次开机约 4 秒时建立，之后每次上电都恢复同一份，因此 `/tmp` 内容、`/proc/uptime` 与进程表都跨"关机"延续——上游记录里明确写着"每次开机同一个 PID 494"，我们观察到的正是这个现象。操作方确认是关机后装卡再开机，流程没有问题。

由此得到一条**必须记住的判据修正**：`uptime` 与重复出现的 PID **不能**用来判断相机是否重启过。要看服务是否在新会话里跑起来，只能看本次日志的标记序列（`S01` 开始、`W01` 之后的内容）。

### v4 诊断脚本的改动

- **线性化**：只保留 `log()` 一个函数（它已被证明可用），去掉 `$!`、后台看门狗、`wait`、`$(( ))`；计数用 `expr`（上游在同一相机上用过）。
- **0x43 改为 fire-and-forget**：后台发出后立即继续，永不阻塞启动流程。
- **编号标记**：`S01…S18`、`W01…W17` 每步一条，中途退出能直接定位到具体步骤。
- **锁残留接管**：锁内写 pid；持有者已不存在则清理并接管，否则退出。信号下 `EXIT trap` 不执行，被强杀的实例会把锁留到重启（干跑复现过）。
- 本地 `dash` + 假工具干跑：`S01→S17`、`W01→W17` 全可达，两条锁分支均正确。

### 轮次 4 结果（决定性进展，2026-10-17）

线性化后**全程跑通**，服务链路第一次真正起来：

| 环节 | 结果 |
|---|---|
| 7 个模块 `insmod` | 全部 rc=0，无符号 / vermagic 问题 |
| `dmesg` | `ambarella_udc: version 2 August 2011`、`uvc_function_bind`、`gadget: h4cam: UVC H.264 + CDC ECM`、`h4cam ready` |
| V4L2 | `/sys/class/video4linux/video0` 已注册，`/dev/video0` 为 `81,0` |
| UDC | 平台设备就绪；`/proc/ambarella/udc` = `Enabled (h4cam: Disconnected)` |
| `usb0` | 已配 `169.254.77.1/16`，`RX/TX packets` 均为 0（尚未插主机） |
| `h4uvc` | 进入重试循环后从未退出（无 `W17`），feeder 正在运行 |

由此确认三件事：

1. v3 的停点确实出在那套构造上——换成线性写法后同一位置顺利通过。
2. **`0x43` 设置失败**：`h4csi set 0x43 1` 报 `gpMbox_txopen: mbox=/to_gpnet errno=No such file or directory` 后 ASSERT。gpNet 邮箱在此状态下不存在，因此"阻止 RTOS 挂起 Linux"的保护**没有生效**，插上主机后若 Linux 被挂起，原因多半在此。
3. `h4dash --prepare-webcam` 返回 rc=1 且无输出：回环 HTTP `/gp/gpControl` 可能未就绪，本轮不影响 gadget。

**注意**：`uptime` = 87160 秒、`R` 路径里的 PID 与上一轮相同。这**不是**没有重启的证据——相机的 Linux 侧是从休眠镜像恢复的，快照在首次开机约 4 秒时建立，之后每次上电恢复同一份，`/tmp`、`uptime` 与进程表都会延续（上游记录里同样写着"每次开机同一个 PID 494"）。操作方已确认是关机后装卡再开机。

### 轮次 5 结果（2026-10-17，首次插上主机）

相机侧时间戳串起来的时间线：

| 时刻 | 事件 |
|---|---|
| 22.5s | `h4uvc` 启动：`camera mode 0, video 1/9/0`，应用预设，`/dev/video0 open, waiting for the host`，`restart stream -> 200` |
| 22–147s | `T1…T12` 全为 `Enabled (h4cam: Disconnected)`，中断计数 0 |
| **147.6s** | **`host connected (speed 3)`** —— 插线，协商到 high-speed |
| 148.2s | `camera in USB mode: no preview until it leaves it`，随即应用预设并 `restart stream -> 200` |
| 157.9s | `gpStream 1121: nice -20` |
| 158–417s | `T13…T38` 全为 `Bussuspend (h4cam: Connected)`、`current_speed=[high-speed]`、中断计数恒为 **128**、`usb0` RX/TX 恒为 0 |
| 417s | `host disconnected` / `stream off`，随后 `Disabled (Disconnected)` |

结论：

1. **总线层面连上了**：VBUS 检测到连接、协商到 high-speed，中断计数由 0 跳到 128。
2. **我们的 gadget 从未被配置**：驱动只在收到 `SET_CONFIGURATION` 时才置 `Configured`（`src/ambarella_udc/ambarella_udc.c:1175`），而 26 次采样全是 `Bussuspend`，一次 `Configured` 都没有。
3. **没有 UVC 类请求**：`setup` / `probe set` / `commit` / `stream on` 一次都没出现。这不能证明枚举失败——`handle_setup` 只接收 UVC 类请求，标准描述符请求由 composite 内核层直接应答。
4. **相机自己处于 USB 模式**：`h4uvc` 判定 status 43 == 7。插线后 **RTOS 进入自己的 USB（MTP）模式并占用端口**，我们的 gadget 只能停在 Bus-suspend。
5. `csi_set(0x43, 1)` 这次返回 **rc=0**（上一轮的 `gpMbox ... ENOENT` 没有复现），"阻止 RTOS 挂起 Linux"的保护生效——这也解释了插线后日志没有中断。

**当前最可能的根因**：插线时 RTOS 抢走 USB 端口，主机遇到的很可能是相机的原厂 MTP 设备而不是 `1d6b:0104`。`h4uvc -p` 的预设里包含 `/command/mode?p=1` + `p=0`（即"让相机离开 USB 模式"的 mode 命令），但这些调用的 HTTP 返回码当时**没有记录**，无法判断是命令没成功、还是成功了但 RTOS 仍不放手。

### 轮次 6 要做什么

为消除上面的不确定性，`h4uvc` 加了两处日志并已重建（`build/tools/h4uvc` = `bca9aa66…`，`verify_build.py` 复核通过：无缺失符号、无错误 vermagic）：

- `apply_preset` 的每条请求现在都打印 HTTP 状态，例如 `preset /command/mode?p=1 -> 200`；
- 状态轮询每 3 秒读一次 status 43，**值一变就打印** `camera status 43 = N (7 = its own USB mode)`。

诊断卡同时改为：前 30 次采样每 **2 秒**一次（枚举窗口很短，10 秒一次会漏掉 `Configured`），之后每 10 秒；**状态一变化就把 `dmesg` 尾部 25 行落盘**，因为 EP0 异常、gadget reset 之类只会出现在内核日志里。

操作仍是同一套 7 步（关机 → 装卡 → 开机 → 等 60–90 秒 → 插 Windows → 等 60–90 秒 → 拔线关机取卡 → 回传 `h4-diag.log`）。

**额外请记一句**：插线那一刻相机屏幕/指示灯有什么变化（是否出现 USB 连接指示、预览是否消失）。这一条能直接区分"RTOS 进了 USB 模式"和"根本没连上"，比我方任何日志都直观。

判读表：

| 日志情况 | 含义 / 下一步 |
|---|---|
| `preset /command/mode?p=1 -> 200` 且随后 `camera status 43 = 0` | RTOS 已离开 USB 模式，问题在别处，看下一行的 UDC 状态 |
| `preset /command/mode… -> 4xx/5xx` | mode 命令被拒，需要换命令或换调用时序 |
| status 43 一直是 7 | RTOS 拒绝离开 USB 模式——当前头号障碍 |
| 出现 `state=[configured]` 且 `setup …` 有输出 | 枚举成功，接着看 probe / commit 与 `stream on` |
| 出现 `Configured` 后立刻 `Bussuspend` | 枚举成功但被主机挂起（主机侧没取流），要看主机是否绑定了驱动 |

### 轮次 6 结果（2026-10-17，枚举第一次成功）

同一份日志里有三个会话，第二个会话只到 `W02` 就消失了：

```
[webcam] W02 fourk=0
h4csi: gpMbox_txopen: 76 mbox=/to_gpnet errno=No such file or directory
h4csi: ASSERT: ...gpmsg_send_timedreceive:73:gpMbox_txopen(via, &txq) == 0
```

这是 `h4.sh` 在**挂载瞬间**发出的 `h4csi set 0x43 1`。gpNet 邮箱当时还没就绪，`h4csi` assert 之后整个进程组随之消失（锁被释放，14 秒后下一次挂载才重来）。**`0x43` 不能在挂载时调**——这条就此定性。

第三个会话用的是带预设日志的 `h4uvc`，时间线（相机侧时间戳）：

| 时刻 | 事件 |
|---|---|
| 22.8–26.1s | 开机预设：`/setting/2/8`、`3/8`、`4/0`、`mode?p=1`、`mode?p=0` 全部 **200** |
| 32.7s | `camera status 43 = 0` —— 相机在插线前**已经离开**自己的 USB 模式 |
| **124.07s** | **`host connected (speed 3)`** |
| 124.36s | 内核：`h4cam gadget: high-speed config #1: Camera + Ethernet`、`uvc_function_set_alt(2, 0)`、`(3, 0)` |
| 124s 采样 | UDC **`Configured (h4cam: Connected)`**，`current_speed=[high-speed]`，中断 0 → **110** |
| 126.26s | `camera status 43 = 7` —— **枚举完成 2 秒后 RTOS 又切回自己的 USB 模式** |
| 126–133s | 预设重放：`mode?p=1 → 200`、`mode?p=0 → 200`、`restart stream -> 200` |
| 133.1s | 内核：16 次 `gopro_chan_cb: Error sending message channel 1 pid 796`，`gpStreamA9: Exiting` 后重启 |
| 136.1s | `camera status 43 = 0` —— 相机再次离开 USB 模式 |
| 136s 起 | UDC 变为 **`Bussuspend`**，此后 **139 次采样（约 23 分钟）全部 Bussuspend**，中断只从 110 到 112 |
| 全程 | **没有任何 `setup` / `probe` / `commit` / `stream on`** |

结论：

1. **枚举第一次成功。** 与轮次 5 的唯一实质差别是：这次插线时相机**不在**自己的 USB 模式下（43 = 0，由开机预设达成）。轮次 5 插线时 43 立刻变 7，端口就没交出来。
2. **RTOS 会在主机枚举完成约 2 秒后把端口收回去。** 结果就是 UDC 停在 `Bussuspend`，而且这个状态是致命的：`ambarella_udc_queue()` 在 `USB_DEV_SUSP_STS` 置位时对**所有**请求返回 `-ESHUTDOWN`（`src/ambarella_udc/ambarella_udc.c`，队列入口），于是 URBs 提交不进去，主机看到的是"已枚举但在线后不说话"。
3. 因此"没有类请求"**不能**解释成"主机没打开摄像头"：在总线已挂起的前提下，任何请求都不可能到达。
4. 上游对这种症状的描述逐字吻合：*"once the RTOS leaves its own USB mode with Wi-Fi idle, it suspends Linux: the USB link stays active but nothing answers. Ask it not to."* 对策就是 CSI key `0x43`。而我们在开机时设过一次，枚举之后 RTOS 又把它清掉了（或被它自己的 USB 模式覆盖）。

### 轮次 7 做了什么

四个改动，都为"下一次开机就能判定"，不再靠猜：

- **UDC 驱动**（`build/modules/ambarella_udc_h4.ko` = `d703a41c…`）：EP0 每次 setup 包都打印 `h4udc: setup rt=.. rq=.. v=.. i=.. l=..`（前 48 个不限制，之后限流），悬起中断改为**先核对 `USB_DEV_SUSP_STS` 再锁存**，未命名中断（`0x00000004`，很可能是 resume）在状态位已清时**撤销锁存的悬起**并调用 `driver->resume`，队列因悬起被拒时按端点打印。这四条把"是主机挂了我们还是驱动锁死了"变成可读的。
- **h4uvc**（`build/tools/h4uvc` = `30000cb4…`）：新增 `sleep_guard()`，通过 `$H4CSI` 在**每次预设前后**重新 `set 0x43 1`（fire-and-forget，`system()` 起后台，绝不阻塞取流线程）；进入 USB 模式的反应从"只认第一次"改为**每次进入都反应**（20 秒下限、最多 8 次）。
- **h4.sh**：挂载时不再调用 `0x43`（就是它把会话带走的）；`webcam.sh` 在 `sleep 15` 之后后台发一次；退出时也不再清 `0x43`（`h4dash` 自己会在 `system/sleep` 前清）。发布版脚本同时去掉 `set -e`、`$!`、`wait`、算术展开，与已验证的线性诊断版一致。
- **status.sh**：每条采样带 `up=`（`/proc/uptime`）与 `t=`（墙钟）——两者增量不一致就说明 **Linux 被挂起过**，这是上游那条描述唯一的观测手段；`state`/`current_speed` 改用真实路径 `/sys/bus/platform/devices/ambarella-udc/udc/*/`；每次状态变化额外读一次 `h4csi get 0x43`（只读），看 RTOS 到底有没有把标志清掉。

操作步骤不变（7 步）。判读表：

| 日志出现 | 含义 / 下一步 |
|---|---|
| `refused, bus suspended (sts=…)` 成片出现 | 队列被悬起位挡住——驱动侧确认，不是主机不取流 |
| `h4udc: setup …` 在 `config #1` 之后继续出现 | 主机还在说话；出现 `rt=21/22` 的类请求即意味着有应用真的在取流 |
| `T… csi 0x43 现值=[key 0x43 … hex 00 …]` | RTOS 把标志清掉了——`sleep guard` 就是为此存在 |
| `sleep guard after preset` 之后 UDC 保持 `Configured` | 这一轮就通了，接着看 probe/commit |
| `h4udc: bus resumed, clearing latched suspend` + 重新 `Configured` | 驱动侧恢复路径生效，可继续验证取流 |
| 仍 `Bussuspend` 且 `0x43` 读数正常 | 悬起不是 `0x43` 能阻止的，下一步改驱动 suspend/resume 语义 |

### 轮次 8（2026-10-19 本机 macOS）：UVC 取流打通，并量出两处规格偏差

macOS 的 AVFoundation 不把 frame-based H.264 交给应用，因此 `ffmpeg -f avfoundation` 只列
`uyvy422/yuyv422/nv12/0rgb/bgr0`，打开设备会阻塞——这解释了上一轮"零 UVC 类请求"。
绕过办法是用户态直接驱动 UVC 状态机（`scripts/uvc_raw_macos.py`，pyusb + libusb）：

```
SET_CUR(PROBE) → GET_CUR(PROBE) → SET_CUR(COMMIT) → 读 bulk ep85 → 按 UVC 载荷头拆帧
```

两处环境约束：

- **必须 root**。流接口被 `UVCAssistant.systemextension` 占用，`claim_interface` 与
  `libusb_detach_kernel_driver`（darwin 上即 `USBInterfaceOpenSeize`）在普通用户下都返回
  `Access denied`；`sudo` 下 `seize` 成功。
- 抢占后若进程异常退出，**设备仍在 `ioreg` 里但 libusb 看不到它**，拔插 USB 线即可恢复，不必重启相机。

实测结果（`--seconds 10`，码流 `build/capture/uvc-1080p.h264`）：

| 指标 | 实测 | 描述符声明 |
|---|---|---|
| 分辨率 | **848×480** | 1920×1080 / 1280×720 |
| 帧率 | **约 25.0 fps**（252 帧 / 10 s） | 29.97 |
| profile / level | **Main / 3.0** | （未声明） |
| 码率 | 8.04 Mbps（8 Mbps 由 `/setting/62` 设定） | — |
| 结构 | 每帧 SEI+AUD+slice，约每 8 帧 IDR+SPS+PPS；252 帧中 1 处解码错误 | — |

结论与原因（上游 `docs/findings.md` 已记录）：

1. **USB 流用的是副编码器**（与 `.LRV` 同一个），1080 档的原生副码流就是 848×480。
   想要 720p 副码流，需要 `--idle720` 那类固件补丁（上游已验证 entry 62 的 848×480 → 1280×720）；
   真正的 1080p/4K 只能走主编码器，也就是 `--webcam-4k` 那条路。
2. **25 fps 来自当前预设的帧率档**。上游验证的 30 fps 用 `08 08 00`（setting 2/3/4），
   而本次启动时状态是 `video 8/9/0`（fps 档 9 = 25 fps），需要显式改到 30 档后复测。
3. 因此描述符当前**不匹配**：主机按 1080p/29.97 协商，收到的却是 848×480/25。
   OBS 会按协商尺寸显示，实际画面尺寸偏小、帧时间也没有 PTS 可依（载荷头只有 2 字节，无 PTS）。

下一轮要做的（都在相机侧，改完即可复测，本机一轮约 5 分钟）：

1. `h4uvc` 在应用预设后把 `/status` 的 2/3/4 字段打印出来，确认 fps 档真的落到 30；
2. 把 UVC 描述符改成与实际一致（先按 848×480@29.97 一档），再复测取流；
3. 视需要试 `--idle720` 固件把副码流提到 1280×720——上游已验证可行，代价是要再刷一次机。

### 轮次 9 准备：4K 与「零 SD 写」的冲突，用 USB 以太网解决

4K 的硬约束是**不写 SD 卡**，而此前唯一的观测通道恰恰是把日志写到卡上。两者冲突，因此在
`h4uvc` 里加了只读的日志服务：

- 4K 固件存在时（`/tmp/hero4-4k-no-sd`），`h4.sh` 把日志写到 **`/tmp/hero4-diag.log`**，卡上一个字节都不写；
- `h4uvc` 起一个独立线程，在 CDC ECM 上监听 **169.254.77.1:2324**，提供 `/diag`、`/log`、`/udc`；
- 主机侧 `scripts/fetch_camera_log_macos.py` 直接抓取，相当于有 shell 时的 `cat`。

```
sudo .venv/bin/python scripts/uvc_raw_macos.py stream --frame 1 --max-frame 2097152 --seconds 10
.venv/bin/python scripts/fetch_camera_log_macos.py --all
```

已就绪的产物：`build/card-diag-4k/`（`h4uvc` = `9275e873…`，含日志服务）、
`build/firmware-webcam-4k/UPDATE/`（三个成员 SHA256 与 manifest **3/3 一致**）。

4K 轮次的验收要点：SPS 必须是 3840×2160@29.97（`h264_4k_guard` 不匹配就拒绝而不是降级）、
实际帧率与码率、**以及卡上是否出现任何新文件**（这是"不写卡"的实证）。

---

## 9. 产物与重建

`build/`、`firmware/`、`upstream/` 均被 `.gitignore` 排除，仓库里只有源码与文档，克隆后需要本地重建。`build/card-*` 是某一时刻的快照、历史上确实出现过过期的情况（见 6.3），所以重建后请比对哈希：

```sh
python3 -m venv .venv && .venv/bin/pip install -r requirements.txt
.venv/bin/python scripts/prepare_firmware.py /path/to/UPDATE.zip
.venv/bin/python scripts/patch_firmware.py /path/to/UPDATE.zip build/new-firmware
bash scripts/build_all.sh
bash scripts/run_checks.sh /path/to/UPDATE.zip
python3 scripts/assemble_card.py build/new-card        # 发布卡
python3 scripts/make_diag_card.py build/new-diag-card  # 诊断卡
```

本地已有的相关目录（不随 git 分发）：

| 目录 | 内容 |
|---|---|
| `build/firmware-usb-wake/UPDATE/` | 已实机刷入的固件更新包；三个成员 SHA256 与 `patch-manifest.json` 一致 |
| `build/card-usb-wake-r3/` | 当前发布卡包（含 `mktemp`、`0x43` 两处修正） |
| `build/card-diag-r3/` | 与 `card-usb-wake-r3` 二进制一致的诊断卡包（脚本版本早于本节修订，实际出包以 `make_diag_card.py` 现算为准） |
| `build/card-usb-wake/` | **已过期**，保留仅作对照；勿再使用 |
| `build/bundle-*` | 异地测试包；不入库，可由 `make_test_bundle.py` 一条命令重现，内容与 `firmware/`、`build/card-*` 重复 |

发布版脚本哈希（可由 `sdcard/` 复现）：

| 文件 | SHA256 |
|---|---|
| `sdcard/h4.sh`（= `card-usb-wake-r3/h4.sh`） | `37556e26e1dce2ff0750ebfba71347bd67c7f2ec33aff33dc1cd85b88ed24569` |
| `sdcard/h4/webcam.sh`（= `card-usb-wake-r3/h4/webcam.sh`） | `47ffae80da070e4cf5c548789d87e38358ecc6e9bf40485d82312382f5864f4e` |
| `sdcard-diag/h4.sh` | `8b58d8294e0862c7ec18e4169a74ce2661b073801e79078920f68702b3b476fb` |
| `sdcard-diag/h4/webcam.sh` | `f65b29169fc865b4edfc07e19ecc2a46b342054e469591cff6f88ce53ca2e67e` |

`h4/` 下模块与工具的哈希取决于交叉编译容器，以 `build/module-check.json` 为准。

---

## 10. 易踩的坑

1. **`mktemp`、`timeout` 在相机上不存在**。写相机侧脚本前先探测命令，不要假设桌面环境的工具集。
2. **不要在相机老版 `sh` 中使用「后台 `$!` + 看门狗 + `wait`」**（后续轮次已证伪该写法会在相机上异常退出，见 `DECISIONS_AND_DEAD_ENDS.md` H12）；非阻塞操作用 `cmd &` 直接继续，或由 C 程序内置超时（如 `h4csi wait 30`）。
3. **`set -e` 会掩盖相机侧失败**。原版 `webcam.sh` 首个 `insmod` 失败即静默终止，诊断版已去掉。
4. **`0x43` 是"抑制挂起"，不是"就绪/唤醒"信号**。见 6.2。
5. **挂载钩子会重复触发**，任何全局状态都要有锁或幂等处理。
6. **`hero4-mode` 必须文件名与内容都精确**：`webcam` 或 `dashcam`，多余的空格、CR、BOM、`.txt` 都会导致静默不启动。
7. **`sdcard/` 才是脚本源码**，`build/card-*/` 是快照，改动后必须重新组装。
8. **从 macOS 拷文件到卡上会生成 `._*` AppleDouble 文件**并随 `cp -R` 进入 RAM 运行目录；对 `insmod` 无害，但会让日志目录清单变长，属预期噪音。
9. **本机沙箱禁止在 `/tmp` 下 `rmdir`**，会让 `tests/test_dispatch.py::test_each_mode_exclusive_and_no_stale_ram` 出现假失败（互斥锁残留）。已用同位置对照实验确认：未修改的旧脚本表现完全相同，与代码无关；相机上 `rmdir` 正常（日志中两次调用都能抢到锁）。把 `TMPDIR` 或测试目录放到工作区内可避免误判。
10. **不要用 `build/card-usb-wake/`**（过期二进制，见 6.3）。

---

## 11. 异地测试（相机不在开发机旁时）

实机测试可能由异地同事执行，双方只通过文件协作。约定如下：

- 开发侧只产出可转发的东西：

  ```sh
  python3 scripts/make_test_bundle.py build/bundle-<日期>
  ```

  产物是一个目录加 `.tar.gz` / `.zip`：固件 `UPDATE/`、发布卡 `card/`、诊断卡 `card-diag/`、`examples/`、
  主机采集脚本 `host/`（Windows 的 `collect_uvc_windows.ps1` 与 Linux 的 `collect_uvc_linux.sh`）、操作手册 `README-FIRST.md` 与 `SHA256SUMS.txt`。
- 两张卡都由 `sdcard/`、`sdcard-diag/` 与已校验的构建产物**现场重建**，因此包里不会出现
  `build/card-usb-wake/` 那种过期快照（见 6.3）。固件成员打包前会与 `patch-manifest.json` 逐一比对哈希。
- 操作方按 `README-FIRST.md`（即 `docs/REMOTE_TEST_RUNBOOK.md`）执行。**操作方的职责只有"碰相机 + 回传日志"**：
  装卡、按顺序开关机、插一次主机、交回 `h4-diag.log`。主机侧不装软件、不跑命令。
- 判读全部在相机侧完成：`h4uvc` 自己会打印 `host connected` / `setup` / `probe` / `commit` / `stream on`，
  `status.sh` 每 10 秒记录 UDC `state` 与收发包计数，主机是否认到设备、是否协商到 H.264 一望可知。
- 因为往返成本高，诊断卡尽量把**一次开机内能拿到的证据全部落盘**（清单见第 3、4 节）。拿到日志前不要远程猜原因，
  先看日志停在哪一行。

主机侧采集脚本是**可选项**，能拿到比日志更硬的证据：`collect_uvc_windows.ps1`（PnP/硬件 ID/事件，
有 ffmpeg 时还能列 DirectShow 格式）与 `collect_uvc_linux.sh`（工具可用性、`lsusb` 与完整描述符、`v4l2-ctl` 设备与格式表、
`dmesg` 中的 usb/uvc 部分、一次真实采集（优先保留相机原始 H.264 码流）以及 `ffprobe` 的帧率/profile/逐帧抽样。
脚本对缺失工具优雅降级，全部结果打进一个压缩包，避免"回传时挑文件"造成的信息丢失。

## 12. 相关文档

| 文档 | 作用 |
|---|---|
| `AGENTS.md` | 交接入口：硬约束、红线、先读什么（面向接手的 AI / 工程师） |
| `docs/AI_HANDOFF.md` | 目标、已验证事实、当前阻塞、下一步（交接主文档） |
| `docs/PROJECT_MAP.md` | 代码/脚本/产物地图，标注哪些产物已过期 |
| `docs/BUILD_AND_VERIFY.md` | 构建、校验、组卡、刷机、上机的确切命令 |
| `docs/DECISIONS_AND_DEAD_ENDS.md` | 设计决策与已证伪的假设（避免重复踩坑） |
| `README.md` | 工程目标、已实现能力、重建命令、接口与限制 |
| `docs/HARDWARE_TESTS.md` | 实机验收流程、逐项验收表、恢复手段 |
| `docs/TEST_RESULTS.md` | 离线验证结果 + 实机结果（正式记录） |
| `docs/REVERSE_ENGINEERING.md` | REA 证据、CSI 键表、补丁区间 |
| `docs/4K30_INVESTIGATION.md` | 4K 主码流实现与未验证项 |
| `docs/USB_WAKE_TEST_TODO.md` | 上机操作清单（逐项可勾选、含日志判读） |
| `docs/REMOTE_TEST_RUNBOOK.md` | 异地同事的操作手册，也是打包产物里的 `README-FIRST.md` |
| `docs/HARDWARE_DEBUG.md` | 本文件：调试方法、根因、交接 |
| `sdcard-diag/README.md` | 诊断脚本说明 |
