#!/bin/bash
# SPDX-License-Identifier: GPL-2.0
# Local source + offline test artifacts; does not redistribute stock firmware.
set -euo pipefail
cd "$(dirname "$0")/.."
.venv/bin/python scripts/verify_build.py
.venv/bin/python scripts/assemble_card.py "${1:?usage: $0 <new-card-output-directory>}"
