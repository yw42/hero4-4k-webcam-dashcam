#!/bin/bash
# SPDX-License-Identifier: GPL-2.0
set -euo pipefail
out=/repo/build/tools
mkdir -p "$out"
arm-linux-gnueabi-gcc -std=gnu99 -O2 -Wall -Wno-unused-parameter -mfpu=neon -mfloat-abi=softfp \
    -I/repo/src/h4uvc -o "$out/h4uvc" /repo/src/h4uvc/h4uvc.c \
    /repo/src/h4uvc/gp_ipc.c /repo/src/h4uvc/sps.c /repo/src/h4uvc/ts-demux.c -lpthread
arm-linux-gnueabi-strip "$out/h4uvc"
file "$out/h4uvc"
