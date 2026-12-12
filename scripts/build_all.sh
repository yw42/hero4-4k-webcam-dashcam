#!/bin/bash
# SPDX-License-Identifier: GPL-2.0
# Build camera code only; no SD card or camera is modified.
set -euo pipefail
cd "$(dirname "$0")/.."
vol=hero4-rea-linux
revision=f30fd5bf6d6c003e8d46836aa0747b22e27497e2
[ -f firmware/v05.00.00/kernel.config ] || { echo 'Run prepare_firmware.py first'; exit 1; }
docker build -t hero4-build docker
docker volume create "$vol" >/dev/null
docker run --rm --platform linux/amd64 -v "$vol":/work hero4-build sh -c \
 '[ -d linux ] || git clone https://github.com/evilwombat/linux-hero4 linux'
docker run --rm --platform linux/amd64 -v "$vol":/work hero4-build sh -c \
 "test \"\$(git -C linux rev-parse HEAD)\" = $revision"
for script in build_modules.sh build_h4cam.sh build_udc.sh build_tools.sh build_h4uvc.sh build_rtos4k.sh; do
 docker run --rm --platform linux/amd64 -v "$vol":/work -v "$PWD":/repo hero4-build "/repo/scripts/$script"
done
docker run --rm --platform linux/amd64 -v "$PWD":/repo hero4-build bash /repo/scripts/check_uvc_control.sh
python=${HERO4_PYTHON:-.venv/bin/python}
"$python" scripts/verify_build.py
