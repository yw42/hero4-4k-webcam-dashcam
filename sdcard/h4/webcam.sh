#!/bin/sh
# SPDX-License-Identifier: GPL-2.0
# No set -e on purpose: every critical step checks its return code explicitly
# and logs to RAM (/tmp/hero4-webcam.log, served read-only on :2324/log).
if [ ! -f /tmp/hero4-fw-unified ] || [ "$(cat /tmp/hero4-fw-unified 2>/dev/null)" != 1 ]; then
 echo "ERROR: unified firmware marker /tmp/hero4-fw-unified missing; refusing to start 4K webcam" >> /tmp/hero4-webcam.log
 exit 1
fi

# Wait safely for /to_gpnet mqueue before touching libcsi.so, then let RTOS settle.
if ! "$H4HOME/h4csi" wait 30 >> /tmp/hero4-webcam.log 2>&1; then
 echo "ERROR: /to_gpnet not ready after 30s; refusing to arm 4K" >> /tmp/hero4-webcam.log
 exit 1
fi
sleep 5

# Battery-only boot protection: if no USB 5V VBUS is present, leave stock camera
# mode untouched (no 4K SD-write lock, no UVC gadget, no mode switch).
if ! "$H4HOME/h4dash" --has-vbus >> /tmp/hero4-webcam.log 2>&1; then
 echo "webcam: no USB VBUS (battery-only boot); skipping 4K arming" >> /tmp/hero4-webcam.log
 exit 0
fi

# Confirm camera is idle and not overheating BEFORE arming RTOS SD-write lock.
if ! "$H4HOME/h4dash" --prepare-webcam >> /tmp/hero4-webcam.log 2>&1; then
 echo "ERROR: prepare-webcam failed before 4K arming; refusing to start" >> /tmp/hero4-webcam.log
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
  *) echo "WARN: invalid or unsupported hero4-bitrate ($_bval, $_bsz B); using default 30 Mbps (78)" >> /tmp/hero4-webcam.log ;;
 esac
fi

armed=0
if "$H4HOME/h4csi" check-num 0x4d 13387 >> /tmp/hero4-webcam.log 2>&1; then
 armed=1
else
 if ! "$H4HOME/h4csi" ready >> /tmp/hero4-webcam.log 2>&1; then
  echo "ERROR: /to_gpnet disappeared before arming; refusing to call libcsi" >> /tmp/hero4-webcam.log
  exit 1
 fi
 # Record pending arming BEFORE sending CSI 0x43=75..81 so an uncertain ACK still
 # blocks dashcam and card-root logging until reboot.
 echo 1 > /tmp/hero4-4k-arming
 echo "webcam: arming 4K ${bitrate_mbps} Mbps via CSI 0x43=$arm_code" >> /tmp/hero4-webcam.log
 "$H4HOME/h4csi" set 0x43 1 >> /tmp/hero4-webcam.log 2>&1
 "$H4HOME/h4csi" set 0x43 "$arm_code" >> /tmp/hero4-webcam.log 2>&1
 for _i in 1 2 3 4 5 6 7 8 9 10; do
  if "$H4HOME/h4csi" check-num 0x4d 13387 >> /tmp/hero4-webcam.log 2>&1; then
   armed=1
   break
  fi
  sleep 1
 done
fi

if [ "$armed" != 1 ]; then
 echo "ERROR: RTOS did not ACK exact CSI 0x4d == 13387; refusing to start 4K (reboot before dashcam)" >> /tmp/hero4-webcam.log
 exit 1
fi
echo 1 > /tmp/hero4-4k-no-sd
rm -f /tmp/hero4-4k-arming
"$H4HOME/h4csi" set 0x43 1 >> /tmp/hero4-webcam.log 2>&1

for m in usb-common udc-core ambarella_udc_h4 libcomposite h4_udc_dev videodev; do
 insmod "$H4HOME/$m.ko" >> /tmp/hero4-webcam.log 2>&1
done
if ! insmod "$H4HOME/h4cam.ko" fourk=1 >> /tmp/hero4-webcam.log 2>&1; then
 if [ ! -d /sys/module/h4cam ]; then
  echo "ERROR: insmod h4cam.ko fourk=1 failed and /sys/module/h4cam absent" >> /tmp/hero4-webcam.log
  exit 1
 fi
fi

[ -c /dev/video0 ] || mknod /dev/video0 c 81 0
# CDC ECM is retained to keep upstream's UVC interface numbering; no shell.
ifconfig usb0 169.254.77.1 netmask 255.255.0.0 up
# Stock iptrules drops non-80/443/8080/8081 TCP; allow read-only :2324 on usb0 only.
iptables -C INPUT -i usb0 -p tcp --dport 2324 -j ACCEPT 2>/dev/null || \
 iptables -I INPUT 1 -i usb0 -p tcp --dport 2324 -j ACCEPT 2>/dev/null
# Raise kernel UDP socket/backlog ceilings before h4uvc calls SO_RCVBUF(2M):
# Linux 3.8 defaults rmem_max to ~160 KB, which truncates 16-30 Mbps 4K IDR bursts.
echo 4194304 > /proc/sys/net/core/rmem_max 2>/dev/null
echo 4194304 > /proc/sys/net/core/wmem_max 2>/dev/null
echo 4096 > /proc/sys/net/core/netdev_max_backlog 2>/dev/null
# 0x43 (CSI_PREVENT_RTOS_DEEP_SLEEP) is re-asserted inside h4uvc around every
# mode change through $H4CSI; on unified firmware g_4k_mode stays latched.
first=1
while true; do
 if [ "$first" = 0 ]; then
  if ! "$H4HOME/h4dash" --prepare-webcam >> /tmp/hero4-webcam.log 2>&1; then
   echo "prepare-webcam failed before restart; waiting 5s" >> /tmp/hero4-webcam.log
   sleep 5
   continue
  fi
 fi
 first=0
 "$H4HOME/h4uvc" --4k -p
 rc=$?
 echo "h4uvc exited rc=$rc" >> /tmp/hero4-webcam.log
 if [ "$rc" = 42 ]; then
  echo "h4uvc requested power-off after USB unplug; exiting webcam loop" >> /tmp/hero4-webcam.log
  exit 0
 fi
 sleep 2
done
