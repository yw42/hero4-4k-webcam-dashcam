#!/bin/sh
# SPDX-License-Identifier: GPL-2.0
# 周期性采样 UDC 状态，写入同一份 h4-diag.log。
#
# 为什么需要它：服务在开机时就起来了，而操作方要等它就绪之后才把 USB 插到主机上。
# 主脚本此时阻塞在 h4uvc 里，无法记录"插入之后"发生了什么，所以用本脚本并行采样。
#
# 采样节奏：前 30 次每 2 秒一次（覆盖插入后的第一分钟——主机会在很短时间内完成
# 枚举并把状态推到 Configured，10 秒一次的采样会直接漏掉这个窗口），之后每 10 秒一次。
#
# 每条都带 up（/proc/uptime 第一列）与 t（date +%s）：
# 两者的增量若不一致，就说明 Linux 被挂起过——上游记录的正是"RTOS 离开自己的 USB
# 模式后挂起 Linux"。这是唯一能证明它到底有没有发生的观测手段。
#
# 状态变化时额外落盘：内核日志尾部（枚举、EP0、gadget reset 只出现在那里，且掉电即失）、
# 中断计数、usb0 收发包，以及 CSI 0x43 的实际值（只读探针：RTOS 是否把"别挂起我"
# 这个标志清掉了，直接决定要不要每次都重设）。
#
# 由 webcam.sh 用 `sh status.sh &` 启动。本脚本即使解析失败也不影响主流程。

LOG="${H4DIAG_LOG:-/tmp/hero4-webcam.log}"
H4HOME="${H4HOME:-/tmp/fuse_d/h4}"
UDCDIR=/sys/bus/platform/devices/ambarella-udc/udc

log() {
  echo "[status] $*" >> "$LOG" 2>/dev/null
}

n=0
prev=""
while true; do
  if [ $n -lt 30 ]; then
    sleep 2
  else
    sleep 10
  fi
  n=$(expr $n + 1)
  up=$(cut -d' ' -f1 /proc/uptime 2>/dev/null)
  now=$(date +%s 2>/dev/null)
  cur=$(cat /proc/ambarella/udc 2>/dev/null)
  st=$(cat "$UDCDIR"/*/state 2>/dev/null)
  sp=$(cat "$UDCDIR"/*/current_speed 2>/dev/null)
  [ -n "$st" ] || st=na
  [ -n "$sp" ] || sp=na
  log "T$n up=[$up] t=[$now] udc=[$cur] state=[$st] speed=[$sp]"
  if [ "$cur" != "$prev" ]; then
    log "T$n 状态变化，落盘内核日志尾部与接口计数"
    # 只保留本工程相关的内核行。整段 tail 会被 ath6kl/gpStream 的噪声淹没：
    # 上一轮每次状态变化写 25 行，其中 20 行与 USB 无关。
    dmesg 2>/dev/null | grep -E "h4cam|h4udc|ambarella_udc|udc_core|libcomposite|usb0|gadget|USB" | tail -40 >> "$LOG"
    grep -E "ambarella-udc" /proc/interrupts >> "$LOG" 2>&1
    ifconfig usb0 2>/dev/null | grep -E "RX packets|TX packets" >> "$LOG" 2>&1
    # 只读探针：0x43 是"阻止 RTOS 深睡眠"标志，0x4d=13387 是 RTOS 4K 不写卡模式确认值。
    probe=$("$H4HOME/h4csi" get 0x43 2>&1)
    ack=$("$H4HOME/h4csi" get 0x4d 2>&1)
    log "T$n csi 0x43=[$probe] 0x4d=[$ack]"
    prev=$cur
  fi
done
