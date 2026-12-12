# HERO4 USB 只读 NAND 备份环境

用途：相机普通 SD 更新/拍照/格式化异常时，经 USB command mode (`4255:0009`) 启动 RAM 中的独立 Linux，读取现有 NAND，先核对再恢复。

用户于 2026-11-12 更新授权：先打通 USB 通信、核对恢复镜像和擦写范围，然后直接恢复原厂固件，接受版本降级，**完整 NAND 备份不再作为前置条件**。这取代此前先备份再恢复的要求。本文所述工具仍仅用于诊断/可选备份，不包含恢复功能；当前备份及恢复均未完成。最新方案见 `docs/RECOVERY_SESSION_20261111_20261112.md` 第 9 节。

## 已准备和边界

- 上游固定为 `evilwombat/gopro-usb-tools@d1aa2bdf33710c79613a8cc461deebd88bac7ef9`；下载与审查文件在 `build/recovery-audit/`。
- `build/usb-backup-bootstrap/gpboot-backup` 为本机 arm64 程序；只允许 `--h4-backup` 参数，底层 USB 写操作仅用于上游启动流程中的外设配置、DDR 初始化和 RAM 装载，不执行 NAND 恢复。寄存器读写失败立即终止。
- 衍生源码改动保存在 `gpboot-backup.patch`。此 patch 应施加于固定上游版本的副本，不能用于其他版本。
- `nand-backup-server` 为 ARM EABI5 静态程序，无 PT_INTERP/PT_DYNAMIC，避免依赖恢复环境里的旧动态库。使用 Zig 0.13.0、`arm-linux-musleabi`、Cortex-A9 目标构建。
- `init` 不启动 telnet/root shell、DHCP、FTP，不挂载 SD 或 NAND 文件系统，不执行卡上脚本或恢复脚本。
- 内核命令行使用 `mtdparts=ambarella_nand:-(nand_full)ro`，不预设固件/校准区的边界。程序打开 MTD 使用 O_RDONLY，且拒绝在 MTD_WRITEABLE 标志存在时提供数据端点。
- C 代码只定义读取相关 MTD ioctl（以及每个打开描述符的 raw/ECC 模式切换），没有擦除、写入、解锁、坏块标记或任意 shell 执行端点。
- 上游内核/DDR/GPIO 初始化仍为第三方软件；编译及模拟测试不是本机实测。尚未证明该内核在此相机上可正常启动，也不能用用户空间只读接口证明内核探测过程的一切内部行为。

## 输出

固定 USB 网络地址 `10.9.9.1:2324`，主机须仅对新出现的相机 USB 网卡临时配置同网段地址。不要修改其他网卡的路由或默认网关。

- `/boot`、`/cmdline`、`/mtd`：固定元数据文件。
- `/info`：实际芯片几何、MTD flags、ECC 计数。
- `/map`：逐 eraseblock 的坏块位置。
- `/data/N`：4 MiB 物理地址跨度的 ECC 纠错数据；坏块位置填 FF，并在 map 中明确标注，地址不压缩。任何正常块读取失败或不可纠错计数增加都会返回错误。
- `/raw/N`：同一物理跨度逐页的原始数据 + OOB，包括坏块；不跳块、不伪造成功。raw/OOB 接口不支持或读取失败时返回错误。

主机 `scripts/fetch_nand_backup.py` 独立读取每个 data 块两遍并比对 SHA256；raw 块读一遍；写入主机后再次校验。元数据、坏块图、各块哈希、完成状态均保留。data 镜像不是精确原始物理克隆：坏块被填充；raw 文件另存物理页/OOB。raw 包含 ECC 前数据，其位错误不能直接当作正常固件差异。

## 验证

已完成（2026-11-11）：

1. `sh -n diagnostics/usb-backup/init`。
2. ARM 静态 ELF 编译及程序头检查。
3. 本机 HOST_TEST 编译，`tests/test_usb_backup.py` 四项通过：范围/方法拒绝、fixture 数据及 OOB 格式、主机完整备份链路与哈希、CPIO 往返及路径保护。
4. `scripts/pack_usb_backup_initrd.py` 重建 newc CPIO/LZMA，并生成 `backup-manifest.json`。

模拟测试使用普通 fixture 文件，不模拟真实 NAND/ECC、USB 控制器或旧内核。此独立恢复环境没有打包 webcam 的模块/工具，不能将这些结果称为 `scripts/verify_build.py` 全绿。

## 可选完整备份流程（尚未完成，不是恢复前置条件）

1. TF 卡留在电脑；相机拔 USB、取出电池，按住顶部快门键插 USB，松开；只读确认 `4255:0009`。
2. 对启动目录中的每项文件与 `backup-manifest.json` 重新计算 SHA256；确认只有备份版 initrd、没有自动恢复命令行。
3. 从该目录运行 `gpboot-backup --h4-backup`。这一步改变 RAM 和外设状态，不能称为完全无写操作；它没有请求 NAND 擦写。
4. 等待相机 USB 网络接口，识别后临时配置主机地址，先读取元数据。若 readonly 标志、分区、几何或 kernel log 不符，停止。
5. 保存完整 data/raw/map 备份并校验后，才分析 PTB、实际固件版本和禁写补丁五个函数。不能仅靠预期分区偏移认定实际布局。
6. 若选择恢复，按最新授权单独核对恢复镜像和擦写范围，准备恢复环境与刷前/刷后核验，无需等待完整备份。默认上游 `--h4-recovery` 不属于此备份程序允许的操作，不能将只读工具误当作刷机程序。

生成目录与源码都不应直接复制到卡上，也不要把分析用 ELF 当作固件刷入。

## 2026-11-12 实机补充

旧版 libusb 打开接口失败，用户以管理员运行也未解决。另建 `build/usb-backup-native-20261112`，用 `native_usb.c` 与 `native-init.patch` 改用 IOKit 控制传输，跳过会卡住的配置描述符缓存/USB 复位路径。备份镜像不变，单独生成哈希清单。

实测：标准设备描述符可读，配置描述符超时；备份装载器第一条 DDR 配置写命令超时并停止，随后固定 DDR 时钟寄存器的只读命令也超时。尚未进入 DDR 测试或镜像装载，未读取/擦写 NAND。超时不能证明那条寄存器写完全没有生效。此路径仍是诊断实验，不是可用恢复方案。完整证据见 `docs/RECOVERY_AUDIT_20261111.md`。

### 诊断探针参数补充

`probe_iokit.c` 默认读取设备与配置描述符，`--read-ddr-clock` 读取设备描述符和固定 DDR 时钟配置寄存器（不涉及 NAND）。新增 `--configure-zero-read` 会先发送标准 `SET_CONFIGURATION(0)`，因此该选项会改变 USB 通信状态，不能称为完全只读；它不写相机寄存器、不装载镜像、不执行 NAND 操作。2026-11-12 实测设置配置成功后，底层读取仍超时。探针 v2/v3 会对第二次请求失败返回非零；旧版探针的退出码不能代替日志中请求状态。
