#!/usr/bin/env bash
# macOS 端 UVC 摄像头枚举与抓流验证脚本
#
# 用法:
#   bash scripts/uvc_probe_macos.sh list
#   bash scripts/uvc_probe_macos.sh capture <avfoundation设备号> [时长秒数] [输出文件]
#
# 说明:
#   1) list    仅列出 AVFoundation 可见的视频设备，不改动任何东西
#   2) capture 从指定设备录制指定时长，保留 H.264 原始码流(-c:v copy)；
#      若设备不提供压缩格式导致失败，自动回退为无重编码参数的录制
#   3) 结束后用 ffprobe 输出格式、分辨率、实际帧率、SPS/profile 关键信息
#   4) 同时保存原始抓包结果到输出文件所在目录，便于后续逐帧核对

set -uo pipefail

FFMPEG="${FFMPEG:-ffmpeg}"
FFPROBE="${FFPROBE:-ffprobe}"

require_tools() {
  for tool in "$FFMPEG" "$FFPROBE"; do
    if ! command -v "$tool" >/dev/null 2>&1; then
      echo "错误：找不到 $tool，请先安装 ffmpeg。" >&2
      exit 1
    fi
  done
}

do_list() {
  echo "=== AVFoundation 视频设备列表 ==="
  "$FFMPEG" -hide_banner -f avfoundation -list_devices true -i "" 2>&1 \
    | sed -n '/AVFoundation video devices/,/AVFoundation audio devices/p'
  echo
  echo "=== 系统 USB 层 GoPro 设备（原厂仍为 StillImage，刷 webcam 固件后应为 1d6b:0104）==="
  ioreg -p IOUSB -l -w 0 2>/dev/null \
    | grep -E "USB Product Name|idVendor|idProduct" | paste - - - 2>/dev/null | head -30
}

do_capture() {
  local dev="${1:?需要 avfoundation 设备号}"
  local secs="${2:-60}"
  local out="${3:-/tmp/gopro-uvc-$(date +%Y%m%d-%H%M%S).mp4}"
  local dir
  dir="$(dirname "$out")"
  mkdir -p "$dir"

  echo "=== 抓流起始：设备 $dev，时长 ${secs}s -> $out ==="
  echo "--- 尝试 1：保留原始压缩码流 (-c:v copy) ---"
  if "$FFMPEG" -hide_banner -y \
      -f avfoundation -framerate 30 -video_size 1920x1080 -i "$dev" \
      -t "$secs" -c:v copy -an "$out"; then
    echo "尝试 1 成功。"
  else
    echo "尝试 1 失败，回退到尝试 2（由 ffmpeg 解码后编码，仅用于确认画面与帧率）。" >&2
    rm -f "$out"
    if ! "$FFMPEG" -hide_banner -y \
        -f avfoundation -framerate 30 -i "$dev" \
        -t "$secs" -an "$out"; then
      echo "错误：两次抓流均失败。请检查相机是否已进入 webcam 模式、是否被其他程序占用。" >&2
      exit 1
    fi
    echo "尝试 2 成功（注意：该文件不代表相机原始输出码流）。"
  fi

  echo
  echo "=== ffprobe 分析 ==="
  "$FFPROBE" -hide_banner -v error \
    -select_streams v:0 \
    -show_entries stream=codec_name,profile,level,width,height,pix_fmt,r_frame_rate,avg_frame_rate,nb_frames,has_b_frames \
    -show_entries stream_tags=language \
    -show_entries format=format_name,duration,size,bit_rate \
    -of default=noprint_wrappers=1 "$out"

  echo
  echo "=== 逐帧时间戳抽样（前 10 帧 + 总帧数）==="
  "$FFPROBE" -hide_banner -v error -select_streams v:0 \
    -show_entries frame=pkt_pts_time,pict_type,key_frame \
    -of csv=p=0 -read_intervals '%+#10' "$out" || true
  "$FFPROBE" -hide_banner -v error -select_streams v:0 -count_frames \
    -show_entries stream=nb_read_frames -of default=noprint_wrappers=1 "$out" 2>/dev/null || true

  echo
  echo "=== 交付校验 ==="
  echo "文件：$out"
  shasum -a 256 "$out"
  echo
  echo "核对要点："
  echo "  1. 分辨率是否为 3840x2160（4K 固件）或 1920x1080 / 1280x720（常规 webcam）"
  echo "  2. avg_frame_rate 是否稳定在 30000/1001（29.97），而非升采样或重复帧"
  echo "  3. profile 是否为 High（4K 固件要求保留原厂 High profile）"
  echo "  4. 时长与总帧数是否与理论值一致（时长 x 29.97）"
}

require_tools

case "${1:-list}" in
  list)    do_list ;;
  capture) shift; do_capture "$@" ;;
  *)
    echo "用法：bash scripts/uvc_probe_macos.sh list" >&2
    echo "      bash scripts/uvc_probe_macos.sh capture <设备号> [时长秒] [输出文件]" >&2
    exit 1
    ;;
esac
