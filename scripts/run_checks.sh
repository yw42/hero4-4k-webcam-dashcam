#!/bin/bash
# SPDX-License-Identifier: GPL-2.0
set -euo pipefail
cd "$(dirname "$0")/.."
export HERO4_UPDATE=${1:?usage: $0 <stock-UPDATE.zip>}
cc -std=c99 -Wall -Wextra -Werror -fsanitize=address,undefined tests/dashcam_test.c -o build/dashcam-test
build/dashcam-test
cc -std=c99 -Wall -Wextra -Werror -fsanitize=address,undefined tests/rtos4k_test.c -o build/rtos4k-test
build/rtos4k-test
cc -std=c99 -Wall -Wextra -Werror -fsanitize=address,undefined tests/uvc_video_test.c src/h4uvc/sps.c -o build/uvc-video-test
build/uvc-video-test
cc -std=c99 -Wall -Wextra -Werror -fsanitize=address,undefined tests/gp_ipc_test.c src/h4uvc/gp_ipc.c -o build/gp-ipc-test
build/gp-ipc-test
.venv/bin/python -m unittest discover -s tests -v
for script in scripts/*.sh; do bash -n "$script"; done
for script in sdcard/h4.sh sdcard/h4/*.sh sdcard-diag/h4.sh sdcard-diag/h4/*.sh; do sh -n "$script"; done
.venv/bin/python scripts/verify_build.py
