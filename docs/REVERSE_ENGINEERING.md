# HERO4 Black v05.00.00 逆向记录

日期：2026-10-12。**全部为离线静态分析；没有执行相机代码或刷机。** 已新增独立于 SD 配置的 USB1 正常启动补丁；Linux 运行代码仍只在相机已启动、SD 钩子可用后生效。

## 固件身份与容器

用户原包 SHA-256：`e61ef955257ec7aa290170fe9e8f7ba274ffdb07a3d750496782c4e0dd944f79`。

| 成员 | 字节数 | SHA-256 |
|---|---:|---|
| camera_firmware.bin | 67196744 | f1be2cce699691cd1cd7754cad51b82fdb0c99c036a913bc11024454ec5e29c1 |
| camera_loaders.bin | 1198156 | d98d52b11e3730a66be64880ebc9207a04ad23f2f139e4db307b263225bc6566 |
| hd4_update.txt | 49 | 8954f40fd968a0bde7956061760ad561222b42fb76dca986e928c529f4c5cb85 |

主固件：224 字节全局头、5 个 256 字节分区头；全局和每分区 CRC32 均正确。内容布局由头和真实字节核验，不仅依据字符串推测。

| 分区 | 容器数据偏移 | 长度 | 头部装载地址 | 分析用途 |
|---|---:|---:|---:|---|
| 0 | 0x1e0 | 6819840 | 0x04c00000 | DSP，保持不变 |
| 1 | 0x6812e0 | 14944368 | 0x03300000 | ARM RTOS |
| 2 | 0x14c1c50 | 11395072 | 0x03c00000 | ROMFS，保持不变 |
| 3 | 0x1f9fd50 | 5069048 | 0x00508000 | Linux 3.8，保持不变 |
| 4 | 0x2475748 | 28966912 | 0x00001000 | UBI/UBIFS |

完整元数据在 `firmware-manifest.json`。内核 IKCONFIG 确认 `CONFIG_MODULES=y`、`CONFIG_USB_GADGET` 未启用、无 MODULE_SIG/MODVERSIONS；允许构建模块是可行性证据，不是结构 ABI 一致或运行成功的证明。

REA 包目录检查：`ev_12b16a362726acb76e0311e83b7ef3944429f882105aa7b5abb43ffa8877a689`；该证据只证明 ZIP 内容与完整性，不证明固件逻辑。

## REA 方法与可复现性

- 原厂 `libcsi.so` 直接作为 ARM ELF 打开，SHA-256 `1131e8159b9fb2b3b240e3f41119b9f268544529b13bc677cf05a03aed6966c9`。
- REA/Ghidra 本会话不能直接选择 ARM 原始段装载参数。因此使用 `scripts/analysis_image.py` 将未改动段字节封装为单段 ELF，虚拟地址使用官方分区头地址。
- RTOS 原段和 loader 第 2 段（容器数据起点 `0x1000c`、基址 `0x03300000`）的 ELF 是**分析用派生产物，不能刷机**。ELF payload 从文件偏移 4096 开始，等于原段；各自 `.json` 保存来源、长度、哈希和映射。
- REA 报告中的地址是该映射下的虚拟地址，映射与实际运行时重定位仍需实机确认。REA 的静态 `observed` 不代表实际执行。
- 完整证据保留在 `build/rea-libcsi.json`、`build/rea-loader.json`、`build/rea-rtos-final.json`；`evidence-index.json` 提供定位索引。Ghidra 临时会话已关闭，原始固件未修改。

## 电源与 USB 启动路径

| 观察 | 地址/证据 | 结论边界 |
|---|---|---|
| loader 初始化电源后按 pending power-down 状态分派 | 0x0339c8b4；`ev_79ab54c1748f0ee1f7d9845a1d178ba83cc8cf221eaa364e4e123817eed7ce23` | case 0 继续，其他 case 调用关机、复位、shutdown 等路径 |
| loader 关机路径最后停在无限循环 | 0x0339f9d0；`ev_b1ac919fb26983505698a13a51aecedf08f0af3f0fb634af7beb1c67248a2cd0` | 主固件的 Linux 脚本无法替代 loader 的早期决策 |
| loader 待机/shutdown 配置唤醒事件及 PMIC | 0x0339fc24；`ev_1cd82279bc570f164d39b8bf6e442518e89c8e0a4b9755c55323460cd364a107` | 唤醒和完整开机为不同政策，不可根据充电画面直接判断 |
| 主 RTOS 的启动原因枚举 | 0x03a8a81c；`ev_a4332a34969c879a6faafd1ebdb72eb39813c442a5ddc93a9883c39bce606997` | 映射与真实字符串确认：2=Power button，3=Shutter，9=USB1 inserted，10=USB1 removed |
| 获取启动原因并执行两阶段 silent boot 判断 | 0x03ae0128 → 0x03a897b0 → 0x03ae0810；`ev_608b202b2793cd9d0c659f69647b183aa4fb50de5f2ff2e662e8aaf3bb25094c`、`ev_adca9bd325172b8c067c99931f1efb14287690edd948c321330d8084d099d9b7` | 第一阶段返回值影响初始化；第二阶段使用同一启动原因等待按键/USB 事件 |
| USB 来电受相机模式和线缆分类影响 | 0x03ae0d90；`ev_ad8561141585605e900da6609d82792eee356dfe061e29ae761d800d73c8b580` | 存在普通 USB 与 KIRKWOOD 分类差异，不能直接硬改为始终通过 |
| USB 插入回调设置状态并投递事件 | 0x03b219d4；`ev_41439a235cdb88030b798e667d0ce60d693d2ed7a38e20c1d8048b14a5b92446` | 表明运行中插入事件如何进入应用，不证明关机自动开机 |
| USB 移除处理投递事件并切换 USB 状态 | 0x03b22de0；`ev_692692f8c3bf6b17e275b61071de9b30fd183df65ce33acfdd6ae9ba1d092501` | 原厂可能先处理关机/休眠事件；Linux 控制器能否及时介入必须实测 |
| app_check_to_proceed_on_vbus_connect | 0x03a8fe94；`ev_c3f315d78dfd82f4176796905116327cbd5ad77c257d77e4f9d8fc66f7af5011` | 是已运行应用中的插入处理入口，不是已证明可安全改动的冷启动钩子 |

启动分支引用的真实日志包括 `silent_boot is to %d`、KIRKWOOD 插线开机以及普通 `USB cable inserted. All done. Shutting down.....`。因此不能用“固件中有 VBUS 字符串”或“Linux 脚本能录制”推出无人值守冷启动成功。

用户选择：专用固件在 USB 来电时正常开机，SD 配置只控制启动后的服务。因此不在早期策略中读取 SD，也不伪造按键启动原因。

本轮通过 REA/Ghidra 重新核验 `0x03ae0810` 和其唯一已解析调用方 `0x03ae0128`，证据保存在 `build/rea-usb-wake.json`：

- 策略函数证据：`ev_b8a6e27c0206614fb56ba86a87017dbb28faac795ff253987ca695717fc666c4`。前面的原因 3、2、8、4、7、6、0、1 分支完全不变。末尾 `cmp r0, #9` 后的 `0x03ae0c8c: bne 0x03ae0c98` 改成 `b 0x03ae0c98`，机器字节 `01 00 00 1a` → `01 00 00 ea`。仅原先会落入静默路径的原因 9 改变行为，其余原因仍走原分支。
- 目标 `0x03ae0c98` 执行 `mov r0, #0`，随后到 `0x03ae0954` 恢复栈与寄存器并返回。直接返回而非仅清零 r6，确保即使以第二阶段参数调用，也不会进入 `0x03ae0d90` 的等待循环。
- 调用方证据：`ev_608b202b2793cd9d0c659f69647b183aa4fb50de5f2ff2e662e8aaf3bb25094c`。`0x03ae0230` 第一次调用的返回值保存在 r5；返回 0 时走正常初始化，`0x03ae02dc` 跳到 `0x03ae0324`，跳过第二次调用。启动原因仍为 9。
- 主固件指令偏移 `0x00e61f6c`，实际变化字节在 `0x00e61f6f`。原包三个成员 SHA-256、原始指令和最终输出 SHA-256 均严格校验；生成包重算并验证 RTOS/global CRC。

以上证明静态启动策略变化，**不证明 PMIC 已实际唤醒或 loader 必然进入 RTOS**。软件关机、完全断电、无电池、不同供电器/线材下的启动原因与路径仍待实测；若报告原因为 0 或 USB2（11），本补丁保留其原厂行为。loader、电源保护代码未修改，但真实低电/过热保护行为仍需硬件验证。不得把正常按键开机代替 USB 唤醒验收。

## 录像、断电与收尾

原厂 `settings.json` 提供 `/command/shutter`、`/command/sub_mode`、`/command/system/sleep`；status 8=system_busy、10=encoding_active、33=sd_status、1=internal_battery_present、6=system_hot。接口名字和字段为原厂内容；参数与 native loop 设置也交叉核对社区作者的 HTTP 记录。

REA 从 `appc_video_record_stop` 字符串追踪到 0x03976614，内部有模式/状态校验和锁，随后调用 0x03a5ac2c，再按录像子模式间接分派：

- `ev_a4056d53f5e2bdb90cdeba5052fdf305be76199f18dd3b653df858029a9261c6`
- `ev_8aef1c23983cd5e0bc27279e5136b7da3ece0d195f279e92e25a25df4917a22a`
- `video_record_stop` 路径 0x03a5afcc 还包含同步、pipeline 停止及状态更新：`ev_cca173407a552a35fbf2985e1d15ff2c64a06d02e48d376d98621815e73b83d4`。

这些观察支持调用原厂停录流程，**尚未完整追踪每个子模式到 MP4 close/flush 回调，也未证明 busy/encoding 归零的精确时序**。本实现等待双状态空闲至少 2 秒并在关机前重新采样和 sync，只能作为待实测的收尾条件。

libcsi 导出签名由 REA `csi_get` 确认，证据 `ev_4f1edf18717d89c5f7e629061bb5ab435f199c635290975c5cc75e6d49165bc8`。该函数通过 gpNet 消息队列读取键，返回长度和状态码，不是直接读取 PMIC 引脚。真实导出 `csi_key_list` 表确认：

| 键 | 名称 | 使用 |
|---|---|---|
| 0x03 | CSI_RECORDING | 交叉核验线索 |
| 0x3d | CSI_BATTERY_EXTERNAL_POWER | 控制器供电采样；尚待验证刷新时延及与充电器的关系 |
| 0x3e | CSI_SD_CARD_STATE | 线索；运行代码使用原厂 HTTP SD 状态 |
| 0x43 | CSI_PREVENT_RTOS_DEEP_SLEEP | 启动自定义服务时设置；放行关机前清零。**它是抑制 RTOS 挂起的标志，不是传感器/CSI 就绪信号**：2026-10-16 实机发现，在挂载钩子触发时调用该键会长时间不返回，因此调用必须限时且不得作为启动门禁；上游在同一位置把该调用放在模块装载与 `ifconfig` 之后单次执行。 |
| 0x55 | CSI_REMOTE_RESUME | 未使用，不能未经追踪就作为 USB 唤醒开关 |

负面/未知样本重置断电确认，不允许关机。启动、停止失败都会重试，但不把 HTTP 200 或“请求接受”当作录制/收尾完成；必须回读状态。

## USB 摄像头与最小补丁

复用上游控制器、平台注册模块、V4L2/UVC bulk 队列和 H.264 feeder。删除 UAC1/AAC 路径，未开放 USB root shell。CDC ECM 因上游 UVC 接口号假设而保留；采集来自相机回环预览，不依赖电脑网络地址。

本地补丁主固件 SHA-256：`1b43c287d8b8c3cf099f2c3ba0b0bde6c56449cf849ed0f3860ff0474c63584d`，改变 **347 字节**。保留分区长度并重新核验 CRC：

- RTOS `0x03ae0c8c` 的 USB1 静默启动条件跳转改为直接返回正常启动；指令仅变 1 字节。
- SD 挂载脚本的一个 UBIFS inode/data node，原地替换并修正节点 CRC；不重新构建整个文件系统。
- RTOS 视频模式表 entry 62 的两组 secondary 尺寸 848×480 → 1920×1080；地址、原尺寸、主尺寸、帧率和码率均校验后才修改。
- 不修改 full-readout/PAL idle entry 63，不加入 S65 内部安装钩子；DSP、ROMFS、内核及加载器逐字节不变。
- 修改区间在生成的 `patch-manifest.json`。输入/output 哈希固定，重复补丁会拒绝。

驱动模块和用户程序已 ARM 交叉编译，模块 vermagic `3.8.0 preempt mod_unload ARMv7`。基于内核 `CONFIG_PAGE_OFFSET=0x40000000` 和真实导出表扫描建立链接核验，全部需要的非弱符号可由原厂内核或打包模块提供；用户程序 glibc 版本要求在原厂 2.17 库中存在。详细依赖和产物哈希见 `build/module-check.json`。这些检查不证明内核结构布局、控制器 ownership 移交或运行时稳定性。

上游只报告 macOS 成功。本地视频专用二进制、最小预览补丁和组合模式均未实测。Windows/Linux 支持 H.264/UVC 的资料只说明方向可行，不是该设备验收通过：

- [Microsoft UVC 类驱动](https://learn.microsoft.com/en-us/windows-hardware/drivers/stream/usb-video-class-driver-overview)
- [Linux H.264 格式](https://cdn.kernel.org/doc/html/latest/userspace-api/media/v4l/pixfmt-compressed.html)

## 原问题完成程度

| 问题 | 当前结论 |
|---|---|
| 固件身份、布局、CRC 与分析环境 | 已完成离线验证 |
| 启动原因、VBUS、充电/待机政策 | 部分完成，有真实函数证据，未覆盖全部硬件状态 |
| USB 来电自动唤醒 | USB1 原因 9 的正常启动补丁已实现、离线验证；真实唤醒未验证 |
| 启动后循环录制和断电状态机 | 已实现并离线自检，实机行为未验证 |
| 文件封装收尾 | 部分追踪，MP4 完整性未验证 |
| 原生 USB 视频代码及构建 | 已完成离线构建与链接核验 |
| macOS / Windows / Linux 摄像头实际采集 | 未验证 |
| 恢复、20 次电源循环、2 小时运行 | 未执行，见 HARDWARE_TESTS.md |

---

## 2026-12-12 逆向增补（TF 刷机状态机、MMU 页表、CSI 双向握手、HTTP 响应与 mqueue）

基于原厂 `v05.00.00` `section_1`（基址 `0x03300000`）与 `rootfs-safe`（`libgpCtrlD.so`、`cgi-bin/gpControl`、`libcsi.so`、`gpNet`）静态反汇编，完整取证见 [`TF_UPDATE_FAILURE_ROOT_CAUSE.md`](TF_UPDATE_FAILURE_ROOT_CAUSE.md)：

| 主题 | 精确地址 / 证据 | 静态结论 |
|---|---|---|
| RTOS 更新状态机与 SD 写依赖 | `Monitor_SdTaskEntry` `0x03a12660`、`AmbaFS_Mount` `0x03b1bd30`（exFAT VolumeDirty `0x03be89d4`）、`SdTask` `0x03a120ec`（`C:\DCIM` / `C:\mdb.db`）、`frw_dfs_get_remaining_space` `0x03965b58`（读 `card_state` @ `0x03ee3da0`）、`fwsm_camload_updating` `0x03a76aec`、`fwsm_camera_updating` `0x03a7670c`、`fwsm_cleaning_up` `0x03a763fc`、`updfile_save` `0x03b77a78` | 开机无条件阻断 5 路 SD 写/擦除会直接导致 exFAT 挂载失败、`card_state=0x10`、`fwsm` 返回 `-5` 立刻报「摄像机更新失败」，且阻断 `updfile_save` 进度写回 |
| RTOS MMU 页表与安全选址 | `0x03d209d8`（页表填充）、`0x03c25ce4`（4KB 小页属性编码） | `.text` `0x03300000..0x03ed5d50` 为 RO+X（`attr=0x00010c0b`）；`.data` `0x03ed6000..0x040e48ab`（含尾页零区至 `0x040e5000` 及 `0x03eec490` / `0x0402fea0` 表项）为 RW 缓存内存（`attr=0x0001060f`）；`.bss` `0x04146000..0x047acc24` 由 scatterload（`0x03ed3df8`）启动清零 |
| 隔离 `.text` 槽位与零引用状态字 | `0x03a1c6a8..0x03a1cea0`（2,040 B，UART `test_btree` 辅助区，0 外部 PC-rel load，入口 `0x03a1cf20` 改为 `return -1`）；`0x040e4f00`（`.data` 尾页全零，全镜像 0 引用） | 无需覆盖原厂 `record_muxer_open`（`0x03a5f18c` 仅首条指令插跳板），实现运行时按需切换双模式 |
| RTOS ↔ Linux CSI 双向通道 | RTOS `wiman_csi_deep_sleep_prevent_cb` `0x03a6f288`（`0x03a6f304` 读 `p_val[0]`）、`wiman_csi_set_num` `0x03a71e8c`（经 `WiMan mqueue` `0x040325ec`，深度 16）；类型表 `0x04032428[0x4d]==0`（4B 数值）；`gpNet` 表 `0x4ba14` 中 `0x43` / `0x4d` 均为 `type=3, persist=0` | `h4csi set 0x43 75` 可无副作用触发 `arm_4k_mode()`，RTOS 回写 `CSI 0x4d=0x344b`（13387）作为 fail-closed 双向确认 |
| 原厂 HTTP API 成功响应格式 | `libgpCtrlD.so` `_Z22http_output_empty_json` `0x24448`（`.rodata` `0x2c63c: "{}\n"`）、`cgi-bin/gpControl` `0xbd44..0xbd74` | `/setting/*` 与 `/command/*` 成功返回 `HTTP 200 {}\n`，`/execute?*` 返回 `{"status":"0"}`（字符串），错误带 `"gperr"` 或非 200 |
| `libcsi.so` mqueue 机制 | `libcsi.so` `gpMbox_txopen` `0x43dc`（`DT_NEEDED: librt.so.1`） | 直接调用 `mq_open("/to_gpnet", O_WRONLY)`；用户态工具可先用 `mq_open("/to_gpnet", O_WRONLY \| O_NONBLOCK)` 安全探活而不触发 assert |

统一 TF-安全双模式固件（`build/firmware-unified-20261212/` SHA-256 `372a6d51…` 与后续多档码率版 `build/firmware-unified-20261212-br16/` SHA-256 `2542262d…`）已于 2026-12-12 实机刷入并通过阶段 1–4 全部核心验收（详见 `docs/TEST_RESULTS.md`）。
