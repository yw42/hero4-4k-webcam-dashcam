#!/bin/bash
# SPDX-License-Identifier: GPL-2.0
# Native Linux host test in hero4-build; no camera access.
set -euo pipefail
gcc -std=gnu99 -O1 -Wall -Wextra -Wno-unused-parameter -Wno-unused-function \
 /repo/tests/uvc_control_test.c /repo/src/h4uvc/gp_ipc.c /repo/src/h4uvc/sps.c /repo/src/h4uvc/ts-demux.c \
 -lpthread -o /repo/build/uvc-control-test
/repo/build/uvc-control-test
