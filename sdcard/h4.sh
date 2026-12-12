#!/bin/sh
# SPDX-License-Identifier: GPL-2.0
# The stock mount hook can fire more than once; the lock keeps one instance.
CARD=$(cd "$(dirname "$0")" && pwd) || exit 1
# Never interfere with TF-card firmware updates or HIBER:1 hibernation capture.
if [ -e "$CARD/UPDATE/hd4_update.txt" ] || [ -e "$CARD/UPDATE/camera_firmware.bin" ]; then
 exit 0
fi
read_mode() {
 _f="$1"
 [ -f "$_f" ] || return 1
 set -- $(wc -c < "$_f" 2>/dev/null)
 _sz="$1"
 _val=$(cat "$_f" 2>/dev/null)
 case "$_val:$_sz" in
  dashcam:7|dashcam:8) mode=dashcam; return 0 ;;
  webcam:6|webcam:7) mode=webcam; return 0 ;;
  *) mode=""; return 1 ;;
 esac
}
mode=""
read_mode "$CARD/hero4-mode" || exit 0
# Refuse dashcam if 4K no-SD-write mode is already armed or arming in this boot.
if [ "$mode" = dashcam ] && { [ -f /tmp/hero4-4k-no-sd ] || [ -f /tmp/hero4-4k-arming ]; }; then exit 0; fi

# A lock whose owner is gone gets taken over. Signals bypass the EXIT trap, so a
# killed instance leaves one behind and it would block every later mount until a
# reboot (reproduced off-camera with dash).
if mkdir /tmp/hero4-mode.lock 2>/dev/null; then
 :
else
 oldpid=$(cat /tmp/hero4-mode.lock/pid 2>/dev/null)
 if [ -n "$oldpid" ] && kill -0 "$oldpid" 2>/dev/null; then exit 0; fi
 rm -rf /tmp/hero4-mode.lock
 mkdir /tmp/hero4-mode.lock 2>/dev/null || exit 0
fi
echo $$ > /tmp/hero4-mode.lock/pid
trap 'rm -rf /tmp/hero4-mode.lock' EXIT

# The HD4.02 rootfs ships no mktemp(1), and the lock above already excludes a
# second instance, so the shell PID is enough to keep the RAM copy unique.
R=/tmp/hero4-runtime.$$
mkdir -p "$R" || exit 1
cp -R "$CARD/h4/." "$R/" || exit 1
chmod 755 "$R"/h4csi "$R"/h4dash "$R"/h4uvc || exit 1

# 0x43 (CSI_PREVENT_RTOS_DEEP_SLEEP) is never called at mount instant: gpNet's
# /to_gpnet mqueue may not exist yet. Both h4csi and h4dash now probe /to_gpnet
# safely before calling libcsi.so, and webcam.sh waits for gpNet before arming
# runtime 4K no-SD-write mode (CSI 0x43=75 -> ACK CSI 0x4d=13387).
case "$mode" in
 dashcam) "$R"/h4dash >> /tmp/hero4-dashcam.log 2>&1 ;;
 webcam) H4HOME="$R" H4CARD="$CARD" H4CSI="$R/h4csi" sh "$R/webcam.sh" >> /tmp/hero4-webcam.log 2>&1 ;;
esac
