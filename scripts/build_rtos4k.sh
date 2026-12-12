#!/bin/bash
# SPDX-License-Identifier: GPL-2.0
# Run in the pinned hero4-build container; produces an offline ARM payload only.
set -euo pipefail
mkdir -p /repo/build/rtos4k
arm-linux-gnueabi-gcc -std=c99 -Os -Wall -Wextra -Werror -marm -march=armv7-a \
 -ffreestanding -fno-builtin -fno-pic -fno-stack-protector \
 -fno-unwind-tables -fno-asynchronous-unwind-tables -nostdlib \
 -Wl,--build-id=none,-T,/repo/src/rtos4k/stream.ld \
 /repo/src/rtos4k/stream.c /repo/src/rtos4k/gates.S -o /repo/build/rtos4k/stream.elf
arm-linux-gnueabi-objcopy -O binary /repo/build/rtos4k/stream.elf /repo/build/rtos4k/stream.bin
arm-linux-gnueabi-nm -n /repo/build/rtos4k/stream.elf
