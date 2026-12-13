> **2026-12-12 架构升级（解决 TF 卡刷机锁死并兼容 dashcam）**：
> 下文原第 5 节和第 7 节记录的是 2026-10-13 早期独立的「开机无条件禁止 SD 写/擦除」实验方案。
> 2026-12-12 已通过实机在片 PTB 与 RTOS 反汇编证实该无条件写门会锁死后续 TF 卡刷机与 `dashcam`（详见 [`TF_UPDATE_FAILURE_ROOT_CAUSE.md`](TF_UPDATE_FAILURE_ROOT_CAUSE.md)）。
> 现已升级为**统一 TF-安全双模式固件**（默认构建 `scripts/patch_firmware.py firmware/UPDATE.zip build/firmware-unified-20261212`）：
> - 双模式 ARM payload（`src/rtos4k/stream.c` + `gates.S`，`-br16` 现为 1,392 字节，SHA-256 `2dd376d0211609668930c0c9262b9cee0d649704ef71dbb99f0afd00ed4713bf`；初版 1,308 字节 `e6c4f1a6…`）链接至 RO+X `.text` 内的隔离 UART 测试槽位 `0x03a1c6a8..0x03a1cea0`，**保留原厂 `record_muxer_open`（`0x03a5f190..0x03a5fd8c`）完整不动**；
> - 易失模式标志 `g_4k_mode` 位于 RW `.data` 尾页全零未使用区 `0x040e4f00`，开机默认 `0`（TF 卡刷机、`dashcam`、拍照、删除全原厂执行）；
> - 仅在 `hero4-mode=webcam` 下由 `webcam.sh` 发送 `CSI 0x43=75`（`-br16` 支持 `75..78` 选档，默认 `75` = 8 Mbps）武装 RTOS，RTOS 热更新 RW `.data` 中的 4K30 Wide idle/码率表项、锁存 `g_4k_mode=1`（同时开启全部 5 路 SD 写/擦除拒绝与 `0x03a60c34` 录像拒绝）并回发 `CSI 0x4d=13387` ACK；`webcam.sh` 与 `h4uvc --4k` 均做 fail-closed 核验，且修复了 `h4uvc --4k` 的 HTTP `200 {}` JSON 校验缺陷并补充 `/status` 回读核对。
> - **实机状态（2026-12-12 已验收通过）**：统一固件 `build/firmware-unified-20261212/`（`372a6d51…`）与多档码率统一固件 `build/firmware-unified-20261212-br16/`（`2542262d…`）均已实机刷入并通过阶段 1–4 核心验收（含二次 TF 刷机、macOS + Win11 A1–A5 10 分钟 17,985 帧零解码错及 OBS 实景预览；详见 `docs/AI_HANDOFF.md` 与 `docs/TEST_RESULTS.md`）。下文保留 2026-10-13 离线初版逆向记录作为历史档案。

# USB 4K30：主码流实验实现与验证边界

2026-10-13。目标为真实 3840×2160 逐行 USB 视频。用户确认本轮没有相机连接，
并明确要求**不写 SD 卡**。不得用边录卡边转 USB 作为替代方案；视频、缓存和日志
只允许进入内存/USB，SD 仅用于读取配置和启动文件。
**已实现专用 4K 主码流离线实验补丁及 UVC 配套程序，硬件状态仍为 NOT RUN。**
普通固件维持 1080p/720p；4K 专用固件只提供 3840×2160p29.97、8 Mbps。
这里记录的是原厂二进制静态证据、实现和上游历史记录，
不是本机硬件测试，也不是硬件不支持 4K USB 的证明。

## 已确认

### 1. 原厂 4K 主编码模式存在，现有预览不是这一路

原包 `camera_firmware.bin` SHA-256：
`f1be2cce699691cd1cd7754cad51b82fdb0c99c036a913bc11024454ec5e29c1`。
从 section 1、基址 `0x03300000` 的模式指针表 `0x04054158` 读取：

| 模式 entry / 地址 | 传感器输入 | 主编码尺寸 | 副 DSP / 副编码尺寸 | 时间基准 |
|---|---|---|---|---|
| 0 / `0x03eec490` | 3840×2160 | 3840×2160 | 432×240 | 90000/3003 |
| 1 / `0x03eec5cc` | 3840×2160 | 3840×2160 | 432×240 | 90000/3600 |
| 62 / `0x03ef1118` | 2000×1500 | 1920×1080 | 848×480 | 90000/3003 |
| 82 / `0x03ef29c8` | 1280×720 | 432×240 | 432×240 | 90000/3003 |

尺寸偏移分别为 `+0x60`、`+0xc4`、`+0x70`、`+0x100`，主/副帧率字段为
`+0xd4` / `+0x110`。90000/3003 是约 29.97 fps，不是精确 30.000 fps。
普通补丁只把 entry 62 的副尺寸改为 1920×1080；将此 entry 的输出尺寸直接
写成 3840×2160，也不能证明来自原生 4K 传感器读出。

### 2. “扩大副预览为 4K”已有失败记录

固定上游版本的 `upstream/hero4-webcam/docs/findings.md` 中，章节
“2026-10-06 (night) — 4K idle preview: --idle4k hangs the RTOS”记录：
把原厂 entry 0 的 4K 传感器配置复制到 idle entry 63，并把副 DSP/编码尺寸
扩大到 3840×2160 后，切回视频模式返回 −3，按键及网络均失去响应，需要拔电池。
这是上游报告，不是本轮重现，也尚未定位为某个确定的硬件限制。

因此本轮未重复生成该已知失败方案，也未在现有测试包中加入它。

### 3. 预览启动确实只启动副编码器

REA/Ghidra 原厂 RTOS 分析 ELF SHA-256：
`2d5d368fd2aab4486ef1d0d9e0f215a64f6a7668fb583da987628453cbff110a`。
地址来自映射原厂字节的分析 ELF，不能把该 ELF 用于刷机。

| 函数 | 静态观察 | Evidence |
|---|---|---|
| `0x03a61100`，日志名 `frw_mft_video_stream_start` | 建立副路 TS muxer，调用 `0x03a6057c(..., 2)` | `ev_393813dc230cf0d612450029da6131b7c4327302a728ddcadda84e1e691a98d4` |
| `0x03a6057c` | 参数 bit 0 决定是否初始化主编码器 ID 0；副编码器 ID 1 有独立配置路径。因此参数 2 不启用主编码器 | `ev_bf270b62e0e0d1f956eb402eb186be262732a2f429529e4f070ddde1c909ad2f` |
| `0x03a6403c` | 主/副路分别读取主尺寸和副尺寸，并有不同的编码参数处理 | `ev_d519c934068dd850b529e77de13fdcfab7d1677aa9d8074cbbb42e164556705d` |
| `0x03a5f18c`，日志名 `record_muxer_open` | mux ID 0 分支包含 MRV 文件创建；副路的 flags=2 分支可以创建 TS muxer而不创建 LRV 文件 | `ev_ee2e537b6ea8847cc132513bef240374387d807645082dc190591ceaf9c4f2ba` |
| `0x03a6227c`，日志名 `video_event_handler` | 根据编码事件的 stream ID 分到两套队列；不能仅改变编码器启动参数就认定主路已接入 TS | `ev_be2c5e93e0c723bfac7545af5fbd483b984c5a469468f13ad1e9df464dee1da6` |
| `0x03a62acc`，日志名 `get_record_frames` | 根据状态位 1/2 消费主/副队列，分别调用 `0x03a62684(0, ...)` / `(1, ...)` | `ev_1627f1d3bd403fea3380f248366414c9954aa782ba23d61a51490769b45b9513` |
| `0x03a62684` | 有效 MP4 mux handle 会先写入录像 muxer；之后仅在 TS handle 有效且 stream ID=1 时调用 `0x03b65704`。主路 ID=0 不会进入当前 TS 分支 | `ev_c596b5cbe70f6ddbf093b2285c1460d5a6145c23ec015aa31c6ad1d998753bc3` |
| `0x03a61620` / `0x03a608b8` | stream-stop 调用停止函数参数 2；停止函数用 bit 0 选择主编码器及其 EOS 等待，不能只改启动端 | `ev_63e839246883f3ce7346d8f068d7085b3cf5f9b7e3c3e4fd380342f891ac11e6`、`ev_a148295a6762fc74cc6445ad6f9f2cc180863166a21a8df5b97486de1d20b8a2` |

记录保存在 `build/rea-4k-rtos.json` 和 `build/rea-4k-routing.json`。
已定位启动、队列消费、TS 选择和停止的相互依赖，专用实现见下文。
保留原队列及消费记账；实际 DSP 缓冲寿命与压力仍需硬件追踪。

### 4. Linux gpStream 没有现成主码流开关

原厂 `usr/local/gopro/bin/gpStream` SHA-256：
`612caf9de189044f8e630cf6809765a6f74abfdf31faf278f6e30f1a364ebd74`。

- `0x00008de0` 固定调用 `gpIpcInit("streaming", ...)`，控制消息是 4 字节
  的 0/1 启停，接收固定 0x540 字节 IPC 消息后转 UDP。Evidence：
  `ev_0ebd9d08819307c567d1eb5b18051f30f7f9bd615cd1a02f6098209fa64df367`。
- `0x000095c0` 参数只有 `p:d:s:`，分别影响目的端口、datagram 大小和
  socket 发送缓冲区，不选择编码器。Evidence：
  `ev_1a721ccc6cfdc6424ee3c119b8380105337457f46cf35b4af3e164975ab9fe3d`。

记录保存在 `build/rea-4k-gpstream.json`。此结论限于已分析的 gpStream 参数与
固定连接路径，不排除 RTOS 其他尚未分析接口。

### 5. 不写卡保护：已实现独立离线实验补丁

`patch_firmware.py --no-sd-write` 在已有 USB 唤醒/1080p 补丁上，另改五个
RTOS 入口为 ARM `mvn r0, #0; bx lr`，在加锁、DMA 和发命令之前返回 −1。
不能返回假成功，否则文件系统会把未保存的数据当作已落盘。

| 入口 | 地址 | 静态证据 |
|---|---|---|
| AmbaSD_WriteSector | `0x039fa7e0` | `ev_1a6f9f98dcff1d769a5d8b26079fc145f05aa13d3bb96f877429e60bbe60dcb6` |
| AmbaSD_Erase | `0x039fa258` | `ev_d48d065b5815f5189022e1d313d5654ce68b673a51a55c60d99745ae312b606b` |
| AmbaSD_WriteSingleBlock | `0x039f75c8` | `ev_a8d632c96b6d921e52bae3e3aa0dfd76a450c0dc15b13e0c186f9d8f73c5b1fd` |
| AmbaSD_WriteMultipleBlock | `0x039f7a10` | `ev_1869d8531823bb1c9e7ba4bd5c8c13d915820ed948b3208c7d385f353d2c8ebc` |
| SD CMD38 erase | `0x039f8cac` | `ev_8411284274b694e89d3864bcf183db075b57b44b3e5abd4f950e49cbae30f15e` |

单块/多块调用的命令构造器 `0x03b33e80` / `0x03b33ff0` 分别写入命令号
24 / 25；擦除构造器 `0x03b3441c` 写入 38。除了普通擦除 API，原厂测试命令
`0x03e8a150` 也直接调用 `0x039f8cac`，因此只拦高层 API 不够。
保留读扇区函数 `0x039fa3b4` 的原始字节。证据保存在 `build/rea-4k-no-sd.json`。

该开关生成**全局拒绝 RTOS 写卡**的独立固件，不依赖 SD 配置，也不能用于行车
录像、拍照存卡或格式化。默认构建的原有固件完全不变，仍允许写卡。
这个补丁不接通 4K 主码流，不改变 UVC 描述符。

```sh
.venv/bin/python scripts/patch_firmware.py --no-sd-write /path/to/UPDATE.zip build/new-no-sd-firmware
```

已生成 `build/firmware-no-sd-write/`，固件 SHA-256：
`4546377c548aebab3b187c834e30e0e7b440908d064fac81be3a6555f4d7a085`。
这仍是**不能直接刷机的离线实验产物**。保护覆盖已确认的 RTOS 写入/擦除入口，
未审计所有可能的直接控制器访问；loader 未修改。尚不能据此承诺整个开机过程
或运行期已经通过“零 SD 写入”实机验收。原厂服务遇到写入失败后能否继续完成
挂载、启动和模式切换，也没有实测。

### 6. 主路接入还缺少独立的时间状态初始化

`record_muxer_open(0, ...)` 在创建 MRV 后才初始化主路的 time scale、frame ticks、
GOP 偏移和帧计数；仅开启主编码器会缺少这些状态。副路 flags=2 的无文件路径
只初始化副路状态，不能直接当作主路初始化使用。

本轮继续确认：`0x03a5fdac(1, 2)` 关闭 TS，避开 flags bit 0 的文件收尾分支
（`ev_0b03cdb0aa2a4d2bf223545f1621b545b9f3c1511fe12b9d401abae1c38ddd8d`）。
`0x03a5ed54` 仅累计已消费字节，**不是 DSP 缓冲归还函数**
（`ev_369f200bf95f4b049de6b295181790a4d778f19bd3a788b6fcbf300a19cfcd38`）。
TS 初始化 `0x03b652fc` 成功返回 **1**，而启动 `0x03b65494` 成功返回 **0**；
后续实现不能把两者都按零成功处理。专用实现按各自返回约定处理初始化和失败回滚，保留原生队列消费逻辑。
不能只改 stream ID 和启动 flag。

## 专用固件已实现的路径

`--webcam-4k` 强制包含上述五个写卡/擦除拒绝入口，原厂录像入口
`0x03a60c34` 也在触碰队列/空间准备之前返回失败。替换原文件 muxer 的
`0x03a5f18c..0x03a5fd8b` 函数体为 `src/rtos4k/stream.c`，严格验证原字节哈希，
保留紧邻的共享 literal pool。链接地址和原厂 ABI 固定在 `stream.ld`。

- 只接受 `stream=1, flags=2` 的内存 TS 请求；拒绝 MRV/LRV、非 4K30 原生配置及已有句柄。
- 主、副路分别初始化时间状态，清零内存流不需要的 SD 空间记账及循环分段标志。
- 4K30 Wide 的 NTSC idle 映射使用原厂 entry 0；保留原生 sensor/DSP 和 432×240 副路，主码率从 60 Mbps 降为 8 Mbps（普通/Protune 都处理）。不扩大副路为 4K。
- 预览开启两套队列和编码器（mask 3），TS 只接主编码 ID 0，四处 TS 时间基准统一读主路状态。
- 停止先等待双路 EOS；失败时保持 muxer/回调活着，不复用可能仍在使用的缓冲区。释放失败可重试，避免第二次 EOS。初始化/启动失败清理内存 muxer 和回调。
- 根文件系统启动钩子写入 RAM 标记 `/tmp/hero4-4k-no-sd`。SD 分发器拒绝 `dashcam`，`webcam.sh` 同步启用 `h4cam fourk=1` 和 `h4uvc --4k -p`。
- UVC 仅宣告 3840×2160 / 333667×100ns；4 个 2 MiB 输出缓冲区，PES 上限 2 MiB。收到真实 4K 逐行 SPS/VUI 和 3003-tick 网格上的 PTS 才转发；损坏、尺寸/时序不符时丢帧并等待新 IDR。4K 不改写 SPS。

8 Mbps 是降低 IPC/Linux/USB 压力的实验值，画质低于原厂 60 Mbps 录像。

**多档码率实机结论与方案 1 / 方案 2 优化（2026-12-12 / 2026-12-13）**：
- **方案 1（`-r13` 直连内核 Netlink，16 / 24 / 30 Mbps 实机通过）**：2026-12-12 实机验证在走原厂 `gpStream` 时 16 Mbps 受 ~9.0–9.5 Mbps / 24.1 fps 上限制约（H22）；2026-12-13 反汇编原厂 `libgpipc.so`（`0xba0` 硬编码 128 KiB `SO_RCVBUF`）、`gpStream`（`0x9274`/`0x99ac` 每 513 包同步 `system()` 写 `/dev/kmsg`）与 Linux 内核 `virtio_rpmsg_bus`（`0x4028b914..0x4028bae8`，2 MiB RX 环 1,024×2,048 B）后，在 `-r13` 中通过 `src/h4uvc/gp_ipc.{h,c}` 实现 `h4uvc` 直连内核 Generic Netlink `"streaming"`（8 MiB 有效 `SO_RCVBUF`、64 包非阻塞排空、彻底绕过 `gpStream` 与 UDP 环回）。2026-12-13 在 `-br16` 固件上实机端到端通过 **16 / 24 / 30 Mbps** 全部三档零丢包与 Apple VideoToolbox `3840x2160` 100% 零报错硬解（30 Mbps 相机侧 70 s `2,100` 帧 `29.97–30.01 fps / 29.96–30.05 Mbps`，USB 15 s `432/432` 帧、14/14 严格 30 帧 GOP、最大单帧 `654.7 KB`、P 帧均值 `107.9 KB`）。
- **方案 2（`-gop30-br60` + `-r14/-r15`，已实机验收定档）**：反汇编 `0x03a64318`（编码器配置）与 `0x03a62684`（复用器 EOG 计数）证实 4K30 entry 0（`0x03eec554`）的 `0x03eec578`/`0x03eec58c` 为标准/Protune GOP `N`（原厂 `15`，与 `0x03eec570 = 30` 相除得 `IdrInterval = 2`，每秒多出 1 个冗余非 IDR I 帧）。新版 `arm_4k_mode(code)` 在武装时将 `0x03eec578`/`0x03eec58c` 写入 `30`（`IdrInterval = 1`，1 IDR + 29 P 帧，保持原厂 CBR `0x03eec57c = 0`）。2026-12-13 实机验证：① **30 Mbps + `N=30`**：相机侧 70 s `2,100` 帧零丢包，USB `436/436` 帧（14/14 严格 30 帧 GOP）VideoToolbox 零报错硬解，第 15 帧 `528 KB` 冗余 I 帧彻底消除（`107 KB`），IDR `+20%`（`514→617 KB`）、P 帧 `+13–14%`（`~93→~105 KB`）；② **45 / 60 Mbps 摸顶（H23）**：精准测出单核 ARM Linux 3.8 + RTOS TS/RPMSG 排空物理上限为 **`38.38 Mbps`**（45M 实测 `25.64 fps / 38.38 Mbps` 并于 33 s 停流；60M 约 12 s 停流）。因此 `-r15` 已将默认档位定档为 **30 Mbps（`CSI 0x43=78`）**，并仅在 `webcam.sh` 中开放稳态档 `8/16/24/30`。
PTS 网格允许丢帧和编码重排，**不证明持续达到 29.97 帧/秒**；必须另测实际解码帧数。
Linux 输出缓冲至少 8 MiB，加上 PES、socket 和原厂服务，占用能否稳定落在设备内存预算内未知。

### 新增静态证据

`build/rea-4k-implementation.json` 保存本次记录：

| 函数 | 结论 | Evidence |
|---|---|---|
| `0x03a697fc` | 消费任务收到 0x10 事件即取帧，不要求录卡状态 | `ev_2bb34700247f7e7050af990c38dce3bbc70718047b139533fe02cdf890a9b104` |
| `0x03a5ee0c` | 比较生产/消费字节差与缓冲容量，不是另一个释放 API | `ev_c06d9c9d18ecb9debe1f3b145a19d5d38b20887904ae9e6159113e71c2d0da2b` |
| `0x03b651b4` | TS free 仅释放已分配且未运行的句柄，成功为 0 | `ev_a76ddf7a01ce58dace4a6a94433bd1d92cf225b87af322dce261decb52ec1dc3` |
| `0x03b655ac` | TS stop 清运行标志；未启动的句柄返回失败 | `ev_ef00a8128d2e14a01b717197cd1fbb65dec87d261079ac49bd7fe52276eaf8b9` |
| `0x03b66590` | 底层提交后直接返回 0，不能借此发现所有后续 DSP 失败 | `ev_0c9e62f02c8a9c079c5418e36d4778dd49be453c5a865bfe838dca35300c4e2d` |

### 离线验证与产物

- RTOS C 主机测试：模式/句柄拒绝、双路时间初始化、TS create/init/start 失败、编码启动失败、EOS 超时保持资源、释放失败重试；ASan/UBSan。
- 真实 x264 High-profile SPS 夹具：尺寸、时序、截断/畸形、PTS 回绕/重排、PES 上限；ASan/UBSan。夹具不是相机采样。
- Linux 主机 UVC 测试：负长度/短请求/超长请求、不支持的 COMMIT、PROBE 归一化、S_FMT 失败清理、原码流复制，以及普通 720p 协商回归。
- 固件测试：逐补丁原字节校验、ARM 分支反汇编、改动范围、分区 CRC、强制禁止写卡、默认固件哈希不变；相机端 ARM 交叉编译和符号兼容检查。

重建先执行 `scripts/build_all.sh`，再执行 `scripts/run_checks.sh UPDATE.zip`。
`patch_firmware.py --webcam-4k UPDATE.zip build/new-4k-firmware` 生成专用固件；
`assemble_card.py build/new-4k-card` 生成独立运行文件，不含 UPDATE 或激活配置。

已生成的 `build/firmware-webcam-4k/` 固件 SHA-256：
`22d28e0c1ec667c4c513a60b55915080e673c64ce3c04689c405e80aa0d9a26e`。
RTOS 负载 736 bytes，SHA-256：
`fa5fd367300d3a95809e6bcf091316016b492e9469405716d468ec65b9f450fd`。

## 硬件剩余项（全部 NOT RUN）

- 只读启动、挂载及原厂写失败后的错误处理；无卡/有卡启动、模式切换、停止重开。
- stock 4K 主编码配置在 idle 下的 DSP 可行性；保留小副路仍不保证不会卡死。
- 真正 3840×2160 逐行 SPS、PTS、活动画面解码、持续 29.97 fps；IDR 峰值、带宽、丢帧、内存和温度。
- 独立测试卡启动、输出、停止和重启前后完整镜像比较；零写命令验收需要 SD 命令跟踪，不能只检查没有 MP4 或镜像最终一致。
- 所有潜在直接控制器访问和 loader 写卡路径尚未审计；当前保护只能确认列出的 RTOS 入口。

本轮没有刷机、没有执行相机端代码。交付是**已实现并离线验证的实验候选**，
不是通过实机验收的 4K30 功能；普通固件的录像功能不受该独立构建影响。
