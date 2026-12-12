#!/bin/sh
# SPDX-License-Identifier: GPL-2.0
# 【诊断版 v5 — 统一安全双模式】
# 1) 检测到 UPDATE/hd4_update.txt 或 UPDATE/camera_firmware.bin 立即退出，绝不干扰刷机与休眠镜像生成
# 2) 在统一固件的 webcam（4K 不写卡）模式下，日志强制写入 /tmp/hero4-diag.log（纯内存，经 169.254.77.1:2324/diag 读取），
#    绝不向 SD 卡写任何字节；dashcam 模式下写 $CARD/h4-diag.log 以便掉电后取证
# 3) 线性保守 sh 写法：无 set -e、无 $! / wait 看门狗、无 $(( )) 算术展开

CARD=$(cd "$(dirname "$0")" && pwd) || exit 1
if [ -e "$CARD/UPDATE/hd4_update.txt" ] || [ -e "$CARD/UPDATE/camera_firmware.bin" ]; then
  exit 0
fi

# 严格按精确字节长度解析 hero4-mode（仅接受精确值或带单个 LF，拒绝 CRLF/BOM/空格/多余空行）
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
read_mode "$CARD/hero4-mode"

# 默认始终写纯内存 /tmp/hero4-diag.log；仅当精确确认 mode=dashcam 且本次开机
# 从未进入或尝试 4K 武装时，才切到 $CARD/h4-diag.log 以便掉电取证。
LOG=/tmp/hero4-diag.log
if [ "$mode" = dashcam ] && [ ! -f /tmp/hero4-4k-no-sd ] && [ ! -f /tmp/hero4-4k-arming ]; then
  LOG="$CARD/h4-diag.log"
fi

log() {
  echo "$*" >> "$LOG" 2>/dev/null
}

log ""
log "=== h4-diag v6 会话开始 ==="
log "S00 日志位置=$LOG （/tmp 表示纯内存路径，经 169.254.77.1:2324/diag 读取）"
log "S01 date=[$(date 2>/dev/null)] unified=$(cat /tmp/hero4-fw-unified 2>/dev/null) armed=$(cat /tmp/hero4-4k-no-sd 2>/dev/null) arming=$(cat /tmp/hero4-4k-arming 2>/dev/null)"
log "S02 uptime:"
cat /proc/uptime >> "$LOG" 2>&1
log "S03 0=$0 CARD=$CARD PWD=$(pwd 2>&1)"
log "S04 检查 hero4-mode"
[ -f "$CARD/hero4-mode" ] || { log "STOP: 无 hero4-mode"; exit 0; }
log "S05 mode=[$mode]"
case "$mode" in
 dashcam|webcam) log "S06 mode 校验通过" ;;
 *) log "STOP: mode 非法或含多余空行/CRLF/BOM"; exit 0 ;;
esac
log "S07 4K 门禁检查"
if [ "$mode" = dashcam ] && { [ -f /tmp/hero4-4k-no-sd ] || [ -f /tmp/hero4-4k-arming ]; }; then
  log "STOP: 本次启动已进入或尝试 4K 不写卡模式，拒绝 dashcam（请重启后再切换）"
  exit 0
fi
log "S08 取锁"
if mkdir /tmp/hero4-mode.lock 2>/dev/null; then
  log "S09 锁已取"
else
  oldpid=$(cat /tmp/hero4-mode.lock/pid 2>/dev/null)
  log "S08b 锁已存在，记录 pid=[$oldpid]"
  if [ -n "$oldpid" ] && kill -0 "$oldpid" 2>/dev/null; then
    log "STOP: 服务正在运行 pid=$oldpid"
    exit 0
  fi
  log "S08c 持有者已不存在，清理残留锁后接管"
  rm -rf /tmp/hero4-mode.lock
  mkdir /tmp/hero4-mode.lock 2>/dev/null || { log "STOP: 清理后仍无法取锁"; exit 0; }
  log "S09 锁已取（接管残留）"
fi
echo $$ > /tmp/hero4-mode.lock/pid
trap 'rm -rf /tmp/hero4-mode.lock' EXIT
R=/tmp/hero4-runtime.$$
log "S10 R=$R"
mkdir -p "$R"
log "S11 mkdir rc=$?"
cp -R "$CARD/h4/." "$R/"
log "S12 cp rc=$?"
chmod 755 "$R"/h4csi "$R"/h4dash "$R"/h4uvc
log "S13 chmod rc=$?"
log "S14 h4csi=$(wc -c < "$R"/h4csi 2>&1) h4uvc=$(wc -c < "$R"/h4uvc 2>&1) h4dash=$(wc -c < "$R"/h4dash 2>&1)"
log "S15 进入模式分支：$mode"
case "$mode" in
 dashcam)
  log "S15a daemons=[$(ps 2>/dev/null | grep -E 'gpNet|gpControl|cherokee' | grep -v grep | tr '\n' ';')]"
  # 逐行 open/write/close 落盘：ambafs 上长驻未关闭的 fd 在休眠/断电时会丢失全部未提交写入
  "$R"/h4dash 2>&1 | while IFS= read -r _line; do
    echo "$_line" >> "$LOG" 2>/dev/null
  done
  ;;
 webcam) H4HOME="$R" H4CARD="$CARD" H4DIAG_LOG="$LOG" H4CSI="$R/h4csi" sh "$R/webcam.sh" >> "$LOG" 2>&1 ;;
esac
log "S16 模式分支返回 rc=$?"
