诊断用插桩脚本（DIAGNOSTIC SCRIPTS）

`h4.sh` 与 `h4/webcam.sh` 是 `sdcard/` 里发布版脚本的插桩版本：**逻辑与判断顺序完全相同**，
额外把执行过程追加到 SD 卡根目录的 `h4-diag.log`。

为什么要这两个文件：相机侧日志在 /tmp、掉电即失，运行包不提供 shell 也不主动写卡，
因此服务在相机内部的状态原本完全不可观测。日志落到卡上是目前唯一的观测通道。

与发布版的差异只有两点：

1. 逐步写 `h4-diag.log`（工具可用性、挂载表、`hero4-mode` 校验、`cp`/`chmod` 返回码、
   每次 `h4csi` 调用的返回码与耗时、`get 9` / `get 0x43` 只读探针、每个 `insmod` 的返回码与内核报错、
   `h4uvc` 每次退出的返回码）。
2. `webcam.sh` 去掉 `set -e`——发布版首个 `insmod` 失败会静默终止，看不到原因。

生成整张诊断卡（在仓库根目录执行，目标目录必须不存在）：

    python3 scripts/make_diag_card.py build/card-diag-new

脚本复用 `scripts/assemble_card.py` 的布局与二进制，只替换上面两个文件，并写出
`h4-diag-manifest.json`，其中包含全卡哈希与发布版脚本哈希，便于事后还原。

注意：诊断版会向 SD 卡写入日志。仅用于 webcam / dashcam 的链路调试，
与 4K「不写卡」约束无关，不要用在 4K 候选固件上。调试结束后换回 `sdcard/` 的发布版脚本，
并删除卡上的 `h4-diag.log`。

背景、根因与判读表见 `docs/HARDWARE_DEBUG.md`。
