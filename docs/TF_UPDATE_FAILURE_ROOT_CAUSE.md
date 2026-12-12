# TF 卡无法继续刷机的根因取证与统一安全双模式架构

> 日期：2026-12-12
> 证据来源：
> 1. 恢复前在片 NAND PTB 实机转储：`build/logs/nand-metadata-20261211-225146/data-000.bin`（`flpart_meta_t` 偏移 `0x21000`）
> 2. 原厂 `HD4.02 v05.00.00` RTOS 反汇编（`firmware/v05.00.00/sections/section_1`，基址 `0x03300000`）
> 3. 原厂 `v05.00.00` Linux rootfs（`cgi-bin/gpControl`、`usr/lib/libgpCtrlD.so`、`usr/lib/libcsi.so`、`usr/local/gopro/bin/gpNet`）

---

## 1. 结论摘要（100% 实机在片校验 + 静态反汇编证实）

1. **原相机锁死时实际运行的是旧版 `--webcam-4k` 固件，而非旧文档推断的 `usb-wake` 固件。**
   - 对恢复前导出的在片 PTB（`data-000.bin`）做分区 CRC32 比对，与旧代码生成的三种变体结果如下：

   | 固件变体 | RTOS (`PRI` / `section_1`) CRC32 | RootFS (`RFS` / `section_4`) CRC32 | 其余 6 分区 (`BST/BLD/PBA/DSP/ROM/LNX`) |
   |---|---|---|---|
   | 原厂 `v05.00.00` | `0x1c2c31e4` | `0xe4a3fda0` | 原厂 |
   | 旧 `usb-wake`（默认） | `0x6b14e294` | `0x6f3aeb85` | 原厂 |
   | 旧 `--no-sd-write` | `0xc5f52961` | `0x6f3aeb85` | 原厂 |
   | **旧 `--webcam-4k`** | **`0xf9b24f44`** | **`0xea1f7e7e`** | 原厂 |
   | **2026-12-11 在片 PTB 实测** | **`0xf9b24f44`**（完全吻合） | **`0xea1f7e7e`**（完全吻合） | 全原厂 |

   - 旧版 `webcam-4k` 之所以已经落入 NAND 却在屏幕显示「摄像机更新失败」：原厂 `hd4_update.txt` 顺序执行 `CAMLOAD:1 → HIBER:1 → CAMERA:1 → HIBER:1`。当时相机从 `usb-wake` 进入 PBA 成功把 `webcam-4k` 的 `PRI`/`RFS` 写进 NAND 后，重启进入刚写入的 `webcam-4k` RTOS 执行收尾（`updfile_save("c:\\update\\hd4_update.txt")`、`HIBER:1`、删除 `c:\update`）。但由于 `webcam-4k` 在开机瞬间就**无条件阻断了全部 5 个 SD 写/擦除入口**，收尾写卡立刻失败并报错，而 `webcam-4k` 已留在 NAND 中，从此锁死了所有后续 TF 卡刷机与写卡操作。

2. **旧版「开机即无条件禁止 SD 写/擦除」直接破坏了原厂 RTOS 更新状态机（4 条独立阻断点）：**
   - **阻断点 A — exFAT 挂载写 VolumeDirty 失败**：`Monitor_SdTaskEntry`（`0x03a12660`）→ `AmbaFS_Mount`（`0x039625dc` → `0x03b1bd30`）在 exFAT（`fs_type == 3`，`0x03b1be20`）下调用 `0x03be89d4` → `0x03be84f8` 向 VBR `+0x6a/+0x6b` 写 VolumeDirty 标志；写入返回 `-1` 后直接报 `Card Monitor mount SD fail`（`0x03a12740`）。
   - **阻断点 B — SD 扫描建库失败导致 `card_state = 0x10`（ERROR）**：`SdTask`（`0x03a120ec`）→ `dcf_ScanRootStep1`（`0x039fed1c`）尝试创建 `C:\DCIM`（`0x039feda4`），失败后置 `card_state = 0x10`（`0x03a123d8`/`0x03a12408`）；`dfs_mdb_refresh_persistent_db`（`0x03a118f8`）调用 `AmbaFS_Chmod("C:\\mdb.db", HIDDEN)`（`0x03a11968`）并断言 `== 0`。
   - **阻断点 C — 进入 PBA 箭头前就被 `fwsm.c` 拒绝**：`fwsm_camload_updating`（`0x03a76aec`）和 `fwsm_camera_updating`（`0x03a7670c`）在校验文件和重启进入 PBA 之前，都会先调用 `0x03a7709c` → `frw_dfs_get_remaining_space`（`0x03965b58`），读取 `*(short *)0x03ee3da0`（`card_state`，经 `0x03a11c04`）。当 `card_state != 3 && card_state != 5` 时返回 `-5`，打印 `[FWUPD] - FAILED SD SPACE CHECK (-5)` 并直接进入 `fwsm_failed(0x1a)`（`0x03a75cbc` → `0x03a74f8c`，屏幕立刻显示「摄像机更新失败」）。
   - **阻断点 D — 多阶段更新进度写回死锁**：即使前段放行，`hd4_update.txt` 也会先执行 `CAMLOAD:1` 再重启回当前 RTOS；`fwsm_cleaning_up`（`0x03a763fc`）必须调用 `updfile_save("c:\\update\\hd4_update.txt")`（`0x03b77a78`）写回 `CAMLOAD:0` 才能推进到 `CAMERA:1`，且 `0x03996c30` 在重启前删除 `C:\MISC\version.txt`、`fwsm_done`（`0x03a76604`）删除 `c:\update`。此外 `updfile_load`（`0x03b7789c` → `0x03b78124`）遇到只读属性的 `hd4_update.txt` 还会调用 `AmbaFS_Chmod`（`0x0396218c`）。只要全局禁止 SD 写入，TF 卡刷机永远无法推进或回滚。
   - 这一根因同时解释了当时复现的全部伴生现象：拍照提示「SD 错误」、机内全部删除静默无效、诊断卡未生成 `h4-diag.log`（RTOS `ambafs` 拒写 + RFS 写了 `/tmp/hero4-4k-no-sd`）。

3. **次生风险 — `sd_script.sh` 与 `h4.sh` 在 `UPDATE/` / `HIBER:1` 期间未避让：**
   - 旧版 `sd_script.sh` 只要检测到卡根有 `h4.sh` 就会在挂载时后台启动，未检查 `UPDATE/` 是否存在。在刷机或 `HIBER:1` 休眠镜像抓取阶段可能干扰启动流程或把 `/tmp/hero4-mode.lock` 冻结进休眠快照。

---

## 2. 同期发现的另外两处高危运行时缺陷

在代码审计与 `rootfs-safe` 反汇编中一并定位并修复了以下阻塞需求落地的缺陷：

1. **HTTP 命令 JSON 判定错误（导致旧版 `h4dash` 与 `h4uvc --4k` 在实机上 100% 误判成功响应为失败）**：
   - 反汇编原厂 `usr/lib/libgpCtrlD.so`（`_Z22http_output_empty_json` @ `0x24448`，`.rodata` `0x2c63c: "{}\n"`）与 `cgi-bin/gpControl`（`0xbd44..0xbd74`）证实：
     - `/gp/gpControl/setting/<id>/<val>` 与 `/gp/gpControl/command/*` 成功时返回 **`HTTP 200` + `{}\n`**（空 JSON 对象）；
     - `/gp/gpControl/execute?...` 成功时返回 `{"status":"0"}`（字符串 `"0"`）；
     - 失败时返回非 200 或带 `"gperr"` / 非零 `"status"`。
   - 旧代码 `src/h4dash/h4dash.c:67` 和 `src/h4uvc/h4uvc.c:204` 均强制要求整数字段 `field(&j, 0, "status") == 0`，对 `{}\n` 与 `{"status":"0"}` 全部返回 `-1`。现已统一替换为 `json.h` 中的 `command_accepted()` 并配合 `/status` 回读校验。

2. **缺少 `/to_gpnet` 安全探活（导致挂载早期的 `h4dash` / `h4csi` 触发 `libcsi.so` 断言并带走进程组）**：
   - 反汇编 `libcsi.so` `gpMbox_txopen`（`0x43dc`）证实底层直接调用 POSIX `mq_open("/to_gpnet", O_WRONLY)`，失败后触发断言中止整个进程组。
   - 现已在 `h4csi` 与 `h4dash` 中链接原厂自带的 `librt.so.1`，所有 `csi_get`/`csi_set` 调用前均先执行非阻塞 `mq_open("/to_gpnet", O_WRONLY | O_NONBLOCK)` 探活，并新增 `h4csi ready` / `h4csi wait [sec]` 子命令。

---

## 3. 统一 TF-安全双模式固件架构（已离线实现并校验，待实机验证）

不再拆分「允许写卡的 `usb-wake`」与「开机锁死写卡的 `--webcam-4k`」两套互斥固件，而是通过**运行时按需武装（Runtime-Armed）**的单一统一固件同时安全满足全部需求：

### 3.1 RTOS 内存布局与安全选址（经 MMU 页表 `0x03d209d8` 静态核实）

- **RO+X `.text` 区（`0x03300000..0x03ed5d50`，MMU `attr=0x00010c0b`）**：
  - 将双模式 payload（`src/rtos4k/stream.c` + `gates.S`，1,308 字节）链接至隔离的 UART 单元测试函数体 `test_btree` 辅助区 **`0x03a1c6a8..0x03a1cea0`**（2,040 字节，静态核实外部 PC-relative load 为 0、仅由 UART 命令入口 `0x03a1cf20` 调用，同时将 `0x03a1cf20` 改为 `mvn r0, #0; bx lr`）。
  - **完整保留原厂 `record_muxer_open`（`0x03a5f190..0x03a5fd8c`）**，因此未武装时行车记录仪录像与原厂拍照/录像路径 100% 原样执行。
- **RW `.data` 区（`0x03ed6000..0x040e48ab`，4KB 对齐页尾到 `0x040e5000`，MMU `attr=0x0001060f`）**：
  - 易失模式标志 `g_4k_mode` 置于 `.data` 尾页全零未使用区 **`0x040e4f00`**（静态核实全镜像 0 引用，冷启动与干净休眠镜像恢复时恒为 `0`）。
  - 4K30 Wide idle 映射标志（`0x0402fea0`）与主码率表项（`0x03eec55c` / `0x03eec580`）同样位于 RW `.data` 区，**静态刷机字节保持原厂值**，仅在进入 4K 武装时于内存中动态改写。

### 3.2 开机默认态（`g_4k_mode == 0`） vs 4K 武装态（`g_4k_mode == 1`）

| 路径 / 钩子 | `g_4k_mode == 0`（默认：TF 刷机 / dashcam / 原厂模式） | `g_4k_mode == 1`（`webcam.sh` 发 `CSI 0x43=75` 后锁存至重启） |
|---|---|---|
| `sd_script.sh` / `h4.sh` | 检测到 `UPDATE/hd4_update.txt` 或 `UPDATE/camera_firmware.bin` 立即跳过 | — |
| 5 个 SD 写/擦除入口（`0x039fa7e0` 等） | 执行原厂 `push` 并跳回 `+4`，**100% 原厂写卡** | 立刻返回 `-1`（**严禁写卡/擦除**） |
| `frw_mft_video_record_start`（`0x03a60c34`） | 100% 原厂录像 | 立刻返回 `-1` |
| `record_muxer_open`（`0x03a5f18c`） | 100% 原厂文件 muxer | 跳转 `nofile_open`（仅允许 4K30 Wide 内存 TS） |
| `frw_mft_video_stream_start/stop`、`write_frame_to_muxer` | 100% 原厂预览 | 主编码器 4K30 Wide → 内存 TS（8 Mbps） |
| 4K30 Wide idle 表 / 码率表 | 原厂（`0x52` / `60 Mbps`） | 内存热切换为 `0x00` / `8 Mbps` |
| 双向确认握手 | `CSI 0x4d` 初始为 `0` | RTOS 调用 `wiman_csi_set_num(0x4d, 0x344b)` 回传 `13387`；`webcam.sh` 与 `h4uvc --4k` **必须读回 `13387` 才启动**（fail-closed） |

- 每次重启/断电后 `g_4k_mode` 自动归 `0`，因此**随时可将新 `UPDATE/` 放入 TF 卡正常刷机或回滚原厂**，彻底根除旧版无条件写门造成的刷机锁死问题。
- 旧版危险参数 `--no-sd-write` 与旧 `--webcam-4k` 已从 `scripts/patch_firmware.py` 中移除并报错拦截，避免误构建锁死包。
