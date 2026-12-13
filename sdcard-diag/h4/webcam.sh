#!/bin/sh
# SPDX-License-Identifier: GPL-2.0
# 【诊断版 v6 — 统一安全双模式】
# 线性脚本：无 set -e、无 $! / wait 看门狗、无 $(( )) 算术展开。
# 1) 要求统一固件能力标记 /tmp/hero4-fw-unified=1，拒绝静默回落旧副码流；
# 2) 先等 /to_gpnet 并运行 --prepare-webcam 确认空闲无过热，再写 /tmp/hero4-4k-arming；
# 3) 通过 CSI 0x43=75 武装 RTOS 4K 不写卡模式，并由 h4csi check-num 0x4d 13387 严格核对 4 字节精确值。

LOG="${H4DIAG_LOG:-/tmp/hero4-webcam.log}"

log() {
  echo "[webcam] $*" >> "$LOG" 2>/dev/null
}

log "W01 启动 H4HOME=[$H4HOME] LOG=[$LOG]"
unified=0
if [ -f /tmp/hero4-fw-unified ]; then
  if [ "$(cat /tmp/hero4-fw-unified 2>&1)" = 1 ]; then
    unified=1
  fi
fi
log "W02 unified=$unified pre_armed=$(cat /tmp/hero4-4k-no-sd 2>/dev/null) arming=$(cat /tmp/hero4-4k-arming 2>/dev/null)"
if [ "$unified" != 1 ]; then
  log "W02b STOP: 缺少统一固件标记 /tmp/hero4-fw-unified=1，拒绝启动（不静默回落副码流）"
  exit 1
fi

out=$("$H4HOME/h4csi" wait 30 2>&1)
rc=$?
log "W03 h4csi wait 30 rc=$rc out=[$out]"
if [ "$rc" != 0 ]; then
  log "W03a STOP: /to_gpnet 等待超时，拒绝武装 4K"
  exit 1
fi
sleep 5
log "W03b sleep 5 settle 完成"

out=$("$H4HOME/h4dash" --has-vbus 2>&1)
rc=$?
log "W03b2 硬件 VBUS 检测 h4dash --has-vbus rc=$rc out=[$out]"
if [ "$rc" != 0 ]; then
  log "W03b3 纯电池开机（无 USB VBUS），跳过 4K 武装与模式切换，保持原厂相机模式"
  exit 0
fi

out=$("$H4HOME/h4dash" --prepare-webcam 2>&1)
rc=$?
log "W03c 武装前 h4dash --prepare-webcam rc=$rc out=[$out]"
if [ "$rc" != 0 ]; then
  log "W03d STOP: 武装前准备检查未通过（过热/忙碌/接口不可用），拒绝武装 4K"
  exit 1
fi

arm_code=78
bitrate_mbps=30
if [ -n "$H4CARD" ] && [ -f "$H4CARD/hero4-bitrate" ]; then
  _bf="$H4CARD/hero4-bitrate"
  set -- $(wc -c < "$_bf" 2>/dev/null)
  _bsz="$1"
  _bval=$(cat "$_bf" 2>/dev/null)
  case "$_bval:$_bsz" in
    8:1|8:2)   arm_code=75; bitrate_mbps=8 ;;
    16:2|16:3) arm_code=76; bitrate_mbps=16 ;;
    24:2|24:3) arm_code=77; bitrate_mbps=24 ;;
    30:2|30:3) arm_code=78; bitrate_mbps=30 ;;
    *) log "W03e WARN: hero4-bitrate 非法或超出稳态上限 ($_bval, $_bsz B)，回退默认 30 Mbps (78)" ;;
  esac
fi
log "W03f 目标码率 ${bitrate_mbps} Mbps (CSI 0x43=$arm_code)"

armed=0
out=$("$H4HOME/h4csi" check-num 0x4d 13387 2>&1)
rc=$?
log "W04 武装前精确核对 CSI 0x4d rc=$rc out=[$out]"
if [ "$rc" = 0 ]; then
  armed=1
else
  if ! "$H4HOME/h4csi" ready >> "$LOG" 2>&1; then
    log "W04a STOP: 武装前 /to_gpnet 不可用，拒绝调用 libcsi"
    exit 1
  fi
  echo 1 > /tmp/hero4-4k-arming
  out=$("$H4HOME/h4csi" set 0x43 1 2>&1)
  log "W04b h4csi set 0x43 1 rc=$? out=[$out]"
  out=$("$H4HOME/h4csi" set 0x43 "$arm_code" 2>&1)
  log "W04c h4csi set 0x43 $arm_code (arm 4K ${bitrate_mbps}Mbps no-SD) rc=$? out=[$out]"
  for _i in 1 2 3 4 5 6 7 8 9 10; do
    out=$("$H4HOME/h4csi" check-num 0x4d 13387 2>&1)
    rc=$?
    log "W04d poll $_i rc=$rc out=[$out]"
    if [ "$rc" = 0 ]; then
      armed=1
      break
    fi
    sleep 1
  done
fi

if [ "$armed" != 1 ]; then
  log "W04e STOP: RTOS 未返回精确确认 CSI 0x4d == 13387，保留 arming 标记并拒绝启动 4K（重启后再切 dashcam）"
  exit 1
fi
echo 1 > /tmp/hero4-4k-no-sd
rm -f /tmp/hero4-4k-arming
out=$("$H4HOME/h4csi" set 0x43 1 2>&1)
log "W04f 已确认 4K 不写卡模式武装成功，重设 0x43=1 rc=$? out=[$out]"

for m in usb-common udc-core ambarella_udc_h4 libcomposite h4_udc_dev videodev; do
  out=$(insmod "$H4HOME/$m.ko" 2>&1)
  log "W05 insmod $m rc=$? out=[$out]"
done
out=$(insmod "$H4HOME/h4cam.ko" fourk=1 2>&1)
rc=$?
log "W06 insmod h4cam fourk=1 rc=$rc out=[$out]"
if [ "$rc" != 0 ] && [ ! -d /sys/module/h4cam ]; then
  log "W06b STOP: h4cam.ko 加载失败且 /sys/module/h4cam 不存在"
  exit 1
fi

log "W07 -- dmesg 尾部 --"
dmesg 2>&1 | tail -40 >> "$LOG"
log "W08 -- /proc/modules --"
head -25 /proc/modules >> "$LOG" 2>&1
log "W09 -- /sys/class/video4linux --"
ls -l /sys/class/video4linux >> "$LOG" 2>&1
log "W10 -- UDC 平台设备 --"
ls -l /sys/bus/platform/devices/ambarella-udc/ >> "$LOG" 2>&1
log "W11 -- /proc/ambarella/udc --"
cat /proc/ambarella/udc >> "$LOG" 2>&1
log "W12 -- /proc/interrupts 中 udc/usb 行 --"
grep -iE "udc|usb" /proc/interrupts >> "$LOG" 2>&1

if [ -c /dev/video0 ]; then
  log "W13 /dev/video0 已存在"
else
  mknod /dev/video0 c 81 0
  log "W13 mknod /dev/video0 rc=$?"
fi
ls -l /dev/video0 >> "$LOG" 2>&1

out=$(ifconfig usb0 169.254.77.1 netmask 255.255.0.0 up 2>&1)
log "W14 ifconfig usb0 rc=$? out=[$out]"
ifconfig usb0 >> "$LOG" 2>&1
out=$(iptables -C INPUT -i usb0 -p tcp --dport 2324 -j ACCEPT 2>&1 || iptables -I INPUT 1 -i usb0 -p tcp --dport 2324 -j ACCEPT 2>&1)
log "W14b iptables usb0:2324 rc=$? out=[$out]"

echo 4194304 > /proc/sys/net/core/rmem_max 2>/dev/null
echo 4194304 > /proc/sys/net/core/wmem_max 2>/dev/null
echo 4096 > /proc/sys/net/core/netdev_max_backlog 2>/dev/null
log "W14c sysctl rmem_max=$(cat /proc/sys/net/core/rmem_max 2>/dev/null) wmem_max=$(cat /proc/sys/net/core/wmem_max 2>/dev/null) backlog=$(cat /proc/sys/net/core/netdev_max_backlog 2>/dev/null)"

log "W15 h4uvc 参数=[--4k -p] H4CSI=[$H4CSI]"
log "W15b 启动周期状态采样（前 30 次每 2 秒，之后每 10 秒）"
sh "$H4HOME/status.sh" >> "$LOG" 2>&1 &
log "W16 进入 h4uvc 重试循环（h4uvc 自身输出直接写入本日志）"
n=0
first=1
while true; do
  if [ "$first" = 0 ]; then
    out=$("$H4HOME/h4dash" --prepare-webcam 2>&1)
    rc=$?
    log "W17b 重启前 prepare-webcam rc=$rc out=[$out]"
    if [ "$rc" != 0 ]; then
      sleep 5
      continue
    fi
  fi
  first=0
  n=$(expr $n + 1)
  "$H4HOME/h4uvc" --4k -p >> "$LOG" 2>&1
  rc=$?
  if [ "$rc" = 42 ]; then
    log "W17 h4uvc 因 USB 拔线触发安全关机 (rc=42)，退出循环"
    exit 0
  fi
  if [ $n -le 10 ]; then
    log "W17 h4uvc 第 $n 次退出 rc=$rc"
  else
    if [ $(expr $n % 30) -eq 0 ]; then
      log "W17 h4uvc 第 $n 次退出 rc=$rc（此后每 30 次记一条）"
    fi
  fi
  sleep 2
done
