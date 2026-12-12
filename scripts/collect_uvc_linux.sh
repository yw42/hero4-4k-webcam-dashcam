#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0
# Collect host-side evidence for the HERO4 USB webcam link on Linux.
#
#   bash collect_uvc_linux.sh [输出目录] [录制秒数] [设备节点]
#
# 默认输出到 report-<时间戳>/，录制 60 秒，设备节点自动取 v4l2-ctl 列出的第一个。
# 结束时把整个目录打包为 <输出目录>.tar.gz —— 把这个压缩包回传即可，不要再挑文件。
#
# 采集内容：系统与工具版本、lsusb 与完整描述符、v4l2-ctl 设备与格式表、
# dmesg 中 usb/uvc 相关部分、一次真实采集（优先保留相机原始 H.264 码流）、
# 对采集文件的 ffprobe 报告与逐帧抽样。
#
# 缺少某个工具不会中断采集，只会在 00-summary.txt 里记为 MISSING。

set -u

OUT=${1:-"report-$(date +%Y%m%d-%H%M%S)"}
SECS=${2:-60}
DEV=${3:-}

if [ -e "$OUT" ]; then
  echo "错误：输出目录已存在：$OUT" >&2
  exit 1
fi
mkdir -p "$OUT" || exit 1

S="$OUT/00-summary.txt"
log() { printf '%s\n' "$*" >> "$S"; }
have() { command -v "$1" > /dev/null 2>&1; }

# run <输出文件> <命令...>
run() {
  local f=$1
  shift
  {
    printf '$ %s\n' "$*"
    "$@" 2>&1
    printf '(rc=%s)\n\n' "$?"
  } >> "$OUT/$f"
}

log "HERO4 USB webcam — host evidence"
log "created: $(date -Is 2>/dev/null || date)"
log "output: $OUT"
log ""

log "== 工具可用性 =="
for t in lsusb v4l2-ctl ffmpeg ffprobe dmesg; do
  if have "$t"; then
    log "  存在 $t  ->  $(command -v "$t")"
  else
    log "  缺失 $t"
  fi
done
log ""

log "== 系统 =="
run 01-system.txt uname -a
if [ -r /etc/os-release ]; then run 01-system.txt cat /etc/os-release; fi
run 01-system.txt date

log "== USB 枚举与描述符 =="
if have lsusb; then
  run 02-usb.txt lsusb
  # 自定义 webcam 服务的预期身份，以及原厂 StillImage 身份（未生效时会出现）
  run 02-usb.txt lsusb -v -d 1d6b:0104
  run 02-usb.txt lsusb -v -d 2672:000e
else
  log "  缺少 lsusb，跳过 02-usb.txt"
fi

log "== V4L2 设备与格式 =="
if have v4l2-ctl; then
  run 03-video.txt v4l2-ctl --list-devices
  for d in $(v4l2-ctl --list-devices 2>/dev/null | grep -o '/dev/video[0-9]*' | sort -u); do
    run 03-video.txt v4l2-ctl --device "$d" --list-formats-ext
    run 03-video.txt v4l2-ctl --device "$d" --info
  done
  if [ -z "$DEV" ]; then
    DEV=$(v4l2-ctl --list-devices 2>/dev/null | grep -o '/dev/video[0-9]*' | head -1)
  fi
else
  log "  缺少 v4l2-ctl，跳过 03-video.txt"
fi

log "== 内核日志（usb/uvc 相关） =="
if have dmesg; then
  { dmesg 2>&1 | grep -iE 'usb|uvc|video|gadget|udc' | tail -200; } > "$OUT/04-dmesg.txt"
  log "  写入 04-dmesg.txt（若为空可能是权限不足，命令输出见下）"
  run 04-dmesg.txt dmesg -T
else
  log "  缺少 dmesg"
fi

log "== 采集 =="
if [ -z "$DEV" ]; then
  log "  未找到视频设备节点，跳过采集"
elif ! have ffmpeg; then
  log "  缺少 ffmpeg，跳过采集"
else
  log "  设备节点：$DEV，时长：${SECS}s"
  if ffmpeg -hide_banner -y -f v4l2 -input_format h264 -i "$DEV" -t "$SECS" -c:v copy -an \
      "$OUT/40-capture-h264.mp4" >> "$OUT/40-capture.log" 2>&1; then
    log "  已保留相机原始 H.264 码流：40-capture-h264.mp4"
  else
    rm -f "$OUT/40-capture-h264.mp4"
    log "  -c copy 失败（设备未提供压缩格式），改为解码后录制"
    if ffmpeg -hide_banner -y -f v4l2 -i "$DEV" -t "$SECS" -an \
        "$OUT/41-capture-decoded.mp4" >> "$OUT/40-capture.log" 2>&1; then
      log "  已录制：41-capture-decoded.mp4（注意：这不是相机的原始输出码流）"
    else
      log "  两次采集均失败，见 40-capture.log"
    fi
  fi
  for f in "$OUT"/4*-capture-*.mp4; do
    [ -f "$f" ] || continue
    if have ffprobe; then
      {
        printf '=== %s ===\n' "$(basename "$f")"
        ffprobe -hide_banner -v error -select_streams v:0 \
          -show_entries stream=codec_name,profile,level,width,height,pix_fmt,r_frame_rate,avg_frame_rate,nb_frames \
          -show_entries format=format_name,duration,size,bit_rate \
          -of default=noprint_wrappers=1 "$f" 2>&1
        printf '\n-- 前 10 帧时间戳与帧类型 --\n'
        ffprobe -hide_banner -v error -select_streams v:0 \
          -show_entries frame=pkt_pts_time,pict_type,key_frame -of csv=p=0 \
          -read_intervals '%+#10' "$f" 2>&1
        printf '\n-- 总帧数 --\n'
        ffprobe -hide_banner -v error -select_streams v:0 -count_frames \
          -show_entries stream=nb_read_frames -of default=noprint_wrappers=1 "$f" 2>&1
        printf '\n'
      } >> "$OUT/50-probe.txt"
      shasum -a 256 "$f" 2>/dev/null >> "$OUT/50-probe.txt" || sha256sum "$f" >> "$OUT/50-probe.txt" 2>/dev/null
    fi
  done
  log "  ffprobe 报告：50-probe.txt"
fi

log ""
log "== 完成 =="
log "把整个 ${OUT}.tar.gz 回传即可，不需要挑选文件。"

if tar -czf "$OUT.tar.gz" "$OUT" 2>/dev/null; then
  echo "已生成：$OUT.tar.gz"
else
  echo "打包失败，请把目录 $OUT 整体压缩后回传。" >&2
fi
echo "摘要：$S"
