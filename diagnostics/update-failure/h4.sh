#!/bin/sh
# SPDX-License-Identifier: GPL-2.0
# Standalone metadata collection on the existing non-4K mount-hook firmware.
# No modules, CSI calls, network services, raw NAND reads or firmware writes.
CARD=$(cd "$(dirname "$0")" && pwd) || exit 1
[ -f /tmp/hero4-4k-no-sd ] && exit 0
LOG="$CARD/h4-update-diag-20261111-v2.log"
echo 'S00 mount hook reached; diagnostic v2' >> "$LOG" 2>/dev/null || exit 1
exec >> "$LOG" 2>&1
echo 'S00a existing locks and mode file'
ls -ld /tmp/hero4-mode.lock /tmp/hero4-update-diag.lock
if [ ! -f "$CARD/hero4-mode" ]; then
 echo 'STOP missing hero4-mode'
 exit 0
fi
mode=$(cat "$CARD/hero4-mode")
if [ "$mode" != webcam ]; then
 echo 'STOP invalid mode'
 exit 0
fi
# Do not collect alongside an existing webcam/dashcam service.
if [ -d /tmp/hero4-mode.lock ]; then
 echo 'STOP existing mode lock (not proof of a live service)'
 cat /tmp/hero4-mode.lock/pid
 exit 0
fi
if ! mkdir /tmp/hero4-update-diag.lock 2>/dev/null; then
 echo 'STOP diagnostic lock unavailable'
 exit 0
fi
trap 'rmdir /tmp/hero4-update-diag.lock 2>/dev/null' EXIT
# Recheck the no-SD marker before continuing after the settling delay.
echo 'S00b waiting 20 seconds'
sleep 20
[ -f /tmp/hero4-4k-no-sd ] && exit 0
echo 'S01 BEGIN update-failure metadata diagnostic v2'
date
echo 'S02 kernel and boot arguments'
uname -a
cat /proc/cmdline
echo 'S03 MTD partition layout (metadata only)'
cat /proc/mtd
echo 'S04 mounts and block partitions'
cat /proc/mounts
cat /proc/partitions
echo 'S05 memory'
cat /proc/meminfo
echo 'S06 MTD geometry and ECC counters, if exposed'
for D in /sys/class/mtd/mtd*; do
 [ -d "$D" ] || continue
 echo "MTD $D"
 for N in name type size erasesize writesize oobsize ecc_strength bitflip_threshold ecc_failures corrected_bits bad_blocks bbt_blocks; do
  if [ -f "$D/$N" ]; then
   echo "$N:"
   cat "$D/$N"
  fi
 done
done
echo 'S07 available tools (do not invoke flash tools)'
for N in nanddump dd sha256sum md5sum dmesg busybox; do
 command -v "$N"
done
echo 'S08 diagnostic locations: names and sizes only'
ls -la /tmp /pref /var/log
echo 'S09 kernel log, non-clearing read'
dmesg
echo 'S10 second kernel log after 10 seconds'
sleep 10
dmesg
echo 'S11 END metadata collection; no NAND backup was performed'
sync
