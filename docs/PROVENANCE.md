# 来源与构建边界

- `src/h4uvc`、`src/h4cam`、`src/ambarella_udc`、`src/h4_udc_dev`、`src/h4csi`、原始补丁算法和 Docker 工具链来自 Victor Torres 的 GPL-2.0 项目 `victor-torres/hero4-webcam`，commit `e6d150e89ec5a069451604de5a699010dccc0b67`。
- 本地修改：移除 AAC/麦克风、网络 shell、内部安装及无关工具；只保留 SD 启动钩子和 1080p 预览尺寸补丁；加入成员/CRC 校验、模式派发、行车控制器、自检和链接验证。
- 原始 USB 模块代码基于 Linux 3.8，内核来自 `evilwombat/linux-hero4`，revision `f30fd5bf6d6c003e8d46836aa0747b22e27497e2`。GPL 源码在构建专用 Docker 卷中，分发二进制时须同时提供精确源码、修改及构建方法。
- 上游完整工作副本仅作本地对照，位于 `upstream/hero4-webcam`，不作为运行时依赖。
- 原厂文件保持本地，来自用户提供的 UPDATE.zip；包内容不能因此宣称已与远端下载文件再次逐字节核对。
- 压缩 ZIP 哈希不同，内部主固件与已知上游基线相同；加载器和配置也由本项目固定精确哈希验证。
- 驱动/程序由 Docker `hero4-build` GCC 4.7.3 ARM EABI 工具链编译。本轮命令与结果保留在 `build/build-*.log`。
- 静态链接验证包括真实内核导出表扫描、模块 vermagic、模块导入依赖和原厂 glibc 版本定义。它不等价于运行时结构 ABI 或 USB 主机互操作验证。

主要资料：

- [GoPro HERO4 更新页](https://gopro.com/en/us/update/hero4)
- [hero4-webcam 源码及实验记录](https://github.com/victor-torres/hero4-webcam)
- [HERO4 固件容器工具](https://github.com/evilwombat/gopro-fw-tools)
- [HERO4 HTTP 控制接口记录](https://github.com/KonradIT/goprowifihack/blob/master/HERO4/WifiCommands.md)
- [Windows UVC 类驱动支持范围](https://learn.microsoft.com/en-us/windows-hardware/drivers/stream/usb-video-class-driver-overview)
- [Linux H.264 V4L2 格式](https://cdn.kernel.org/doc/html/latest/userspace-api/media/v4l/pixfmt-compressed.html)
