# GoPro HERO4 Black — Dashcam & Zero-SD-Write 4K30 Driverless USB Webcam

> **Language / 语言**：[简体中文](README.md) | English
> **Interactive Showcase**：[docs/showcase.html](docs/showcase.html) ([Live Demo](https://yw42.github.io/hero4-4k-webcam-dashcam/))

Reverse-engineering and custom firmware/runtime toolkit for the **GoPro HERO4 Black (`HD4.02`, stock firmware `v05.00.00`)**. With a single **TF-update-safe unified dual-mode firmware patch** and custom Ambarella A9 Linux/RTOS components, the camera switches cleanly between two modes via a root SD file:

1. **Dashcam Mode (`hero4-mode=dashcam`)**: Auto power-on on USB 5V → starts native **5-minute loop recording** → cleanly stops recording, finalizes the MP4, and powers off after ≥3 s of USB power loss. Pure-battery manual boot is untouched, and manual stop is respected.
2. **4K30 Zero-SD-Write Driverless Webcam Mode (`hero4-mode=webcam`)**: Auto power-on on USB 5V → arms the RTOS 4K30 Wide main encoder (`3840×2160 @ 29.97 fps`, H.264 High@5.1, **30 Mbps + `N=30` GOP default**) at runtime → streams memory-only TS over direct kernel Generic Netlink → UVC 1.1 bulk with **zero SD card writes**. Works driverless on Windows 11 (`usbvideo.inf`) and macOS, verified in OBS Studio 33.0.3 (NVDEC 29.970 fps / 0 skipped frames), and powers off cleanly 3 s after unplugging USB.

> [!WARNING]
> **Disclaimer & Copyright Notice**
> - This is an unofficial reverse-engineering and open-source project and is not affiliated with GoPro, Inc. `GoPro` and `HERO4` are trademarks of GoPro, Inc.
> - Flashing custom firmware carries a risk of bricking your camera. Read [TF Update Safety & Root Cause](docs/TF_UPDATE_FAILURE_ROOT_CAUSE.md) and the [USB Low-Level Recovery Guide](docs/USB_RECOVERY_GUIDE.md) before proceeding. Use at your own risk.
> - **No proprietary GoPro firmware binaries are distributed in this repository or its Releases.** You must supply your own official `HD4.02 v05.00.00` `UPDATE.zip` and patch it locally.

---

## Highlights & Hardware Verification

| Component | Verified Status (HERO4 Black `HD4.02`, stock `v05.00.00`) |
|---|---|
| **Unified TF-Safe Firmware** | ✅ USB1 auto power-on (tested with and without SD card); default boot state keeps 100% stock SD read/write, **preserving future TF card firmware updates and stock rollback** (verified with consecutive TF card flashes); automatically skips custom hooks when `UPDATE/` is present |
| **Dashcam (`dashcam`)** | ✅ Reads Ambarella A9 hardware VBUS (`VIC_RAW_STA_REG` `0x60003008` bit 0) via read-only `/dev/mem` to avoid stock charging-pause false positives; verified pure-battery pass-through, USB auto loop recording, manual-stop respect, and 3 s power-loss stop + 2 s idle safe shutdown |
| **4K30 Zero-SD-Write Webcam (`webcam`)** | ✅ Runtime `CSI 0x43=75 → 0x4d=13387` exact handshake latches per-boot RTOS SD-write gates (all 5 RTOS SD write/erase hooks + record start fail-closed); routes 4K30 Wide main encoder to memory TS → UVC 1.1 bulk with **zero video/log SD writes** (diagnostics stay in `/tmp`, read-only via `169.254.77.1:2324`) |
| **Windows 11 + OBS Verification** | ✅ Fixed UVC 1.1 Processing Unit descriptor (12 B with `bmVideoStandards`) and `ambarella_udc` bulk reopen hang: enumerates driverless via stock `usbvideo.inf` (`Status: OK`); **30 Mbps `N=30` battery-less pure USB OBS Studio 33.0.3 24-min live soak: 42,633 frames / exact 29.970 fps / 0 skipped frames / 1.21–1.92 ms render / 1.84–2.10% CPU / DirectShow 30.00 Mbps 0 decode errors** (plus 22-min battery-in 39,120 frames and 10-min 8 Mbps 17,985 frames); **10/10 stream reopen + selective-suspend recovery**; pure-battery protection and 3 s USB-unplug safe power-off |
| **macOS Verification** | ✅ Verified `1d6b:0104` `3840×2160 @ 29.97 fps` negotiation, 300/300 frames VideoToolbox hardware decode with 0 errors, and before/after SD snapshot confirming zero video/log writes |
| **SD-less USB Low-Level Recovery** | ✅ Verified end-to-end on Windows 11 via Ambarella USB boot mode (`4255:0009`) + USB RNDIS Ethernet: full 9-partition restore with SHA-256 readback verification in ~3 minutes ([docs/USB_RECOVERY_GUIDE.md](docs/USB_RECOVERY_GUIDE.md)) |

> **4K Bitrate, GOP Tuning & Hardware Ceiling**: Earlier A/B tests proved the stock Linux userspace relay `gpStream` (`libgpipc.so` hardcodes a 128 KiB Netlink buffer and synchronously calls `system()` every 513 packets) saturates at **~9.0–9.5 Mbps**. `h4uvc` now connects **directly to the kernel Generic Netlink `"streaming"` channel** (8 MiB effective `SO_RCVBUF`, bypassing `gpStream` and UDP loopback; `--gpstream` kept for fallback), and the `-gop30-br60` unified firmware raises runtime 4K30 GOP `N` from `15` to `30` (eliminating the redundant 528 KB half-GOP non-IDR I-frame: at 30 Mbps, IDR `+20%`, P-frames `+13–14%`). Hardware sweeps measured the exact single-core ARM Linux 3.8 + RPMSG drain ceiling at **`38.38 Mbps`** (45/60 Mbps stall after filling RTOS buffers; see H23). **`30 Mbps + N=30` (`CSI 0x43=78`)** sits cleanly in the sweet spot (~22% headroom, 70 s zero-drop camera soak + `436/436` 0-error VideoToolbox `3840×2160` decode) and is now the **`-r15` default** (optional SD-root `hero4-bitrate` accepts `8`/`16`/`24`/`30`; use `8` on legacy `firmware-unified-20261212`). See [docs/DECISIONS_AND_DEAD_ENDS.md](docs/DECISIONS_AND_DEAD_ENDS.md).

---

## Prerequisites

- **Camera**: GoPro HERO4 Black (`HD4.02`) and an official **`v05.00.00`** `UPDATE.zip`.
- **Host**: macOS or Linux with:
  - Python 3.10+
  - Docker (runs the `hero4-build` GCC 4.7.3 ARM EABI toolchain and Linux 3.8 kernel tree; Apple Silicon uses `--platform linux/amd64`)
  - Host C compiler (`cc` / `clang` / `gcc`) for unit tests

---

## Quick Start

### 1. Set Up Python Environment & Unpack Stock Firmware

```sh
python3 -m venv .venv
.venv/bin/pip install -r requirements.txt

# Unpack your stock HERO4 Black v05.00.00 UPDATE.zip into local firmware/ (gitignored)
.venv/bin/python scripts/prepare_firmware.py /path/to/UPDATE.zip
```

### 2. Build Kernel Modules, Camera Tools & RTOS 4K Payload

```sh
bash scripts/build_all.sh
```

This builds `ambarella_udc_h4.ko`, `h4_udc_dev.ko`, `h4cam.ko`, `h4csi`, `h4dash`, `h4uvc`, and the RTOS dual-mode payload inside Docker, and generates `build/module-check.json` verifying kernel exported symbols, `vermagic`, and glibc ABI.

### 3. Patch Firmware, Run Checks & Assemble SD Card

```sh
# 1) Generate unified TF-safe dual-mode firmware package (strict SHA-256 & partition CRC checks)
.venv/bin/python scripts/patch_firmware.py /path/to/UPDATE.zip build/firmware-unified

# 2) Run full offline checks (C ASan/UBSan + Python tests + shell syntax + symbol/ABI check)
bash scripts/run_checks.sh /path/to/UPDATE.zip

# 3) Assemble release SD card runtime bundle (without UPDATE/ or activation file)
.venv/bin/python scripts/assemble_card.py build/card-unified
```

### 4. Flash & Activate a Mode

1. **Verify hashes**: Compare SHA-256 of all three files in `build/firmware-unified/UPDATE/` against `patch-manifest.json`. On macOS, run `dot_clean -m /Volumes/<VOL>/UPDATE` after copying to remove `._*` AppleDouble files.
2. **Flash unified firmware**: Copy `build/firmware-unified/UPDATE` to the root of a FAT32/exFAT microSD card, insert into the camera, and power on. Wait for the update and reboot to finish (`UPDATE/` is removed automatically by the camera).
3. **Deploy runtime files**: Copy the contents of `build/card-unified/` to the microSD card root.
4. **Select mode**: Create an exact plain-text file named **`hero4-mode`** at the microSD root containing either (no CRLF, no spaces, no BOM — copy from `examples/hero4-mode.dashcam` or `examples/hero4-mode.webcam`):
   - `dashcam` — Dashcam mode
   - `webcam` — 4K30 zero-SD-write USB webcam mode
5. **Disable or revert to stock**:
   - Delete `hero4-mode` to disable custom services (USB1 auto power-on lives in the firmware).
   - To fully restore stock behavior, flash the official `v05.00.00` `UPDATE/` via standard TF card update.

---

## Known Limitations

- **Loop recording scope**: `dashcam` uses native 5-minute loop overwrite (`setting 6=1`), which only rotates the active loop session and does not delete unrelated files on the card.
- **No audio or remote shell**: Audio/AAC capture, network root shell, and internal flash installation from upstream were intentionally removed.
- **USB VID/PID**: Keeps upstream's `1d6b:0104` composite gadget (CDC ECM `usb0` + UVC 1.1) for personal/experimental use only.
- **Community testing welcome**: Linux 6.x `uvcvideo` spot-checks and 2+ hour thermal/endurance runs are welcome contributions.

---

## Repository Layout & Documentation

Most deep-dive engineering documents under `docs/` are written in Chinese:

- `src/h4cam/`, `src/ambarella_udc/`, `src/h4_udc_dev/`: Linux 3.8 UVC 1.1 gadget and fixed Ambarella UDC drivers
- `src/h4uvc/`, `src/h4dash/`, `src/h4csi/`: 4K TS-to-UVC streamer, hardware-VBUS dashcam daemon, and CSI helper
- `src/rtos4k/`: Ambarella RTOS 4K30 stream-routing and runtime SD-write-gate ARM payload
- `scripts/`: Firmware unpacker/patcher, Docker build scripts, ABI checker, card assembler, UVC capture, and USB recovery scripts
- `sdcard/`, `sdcard-diag/`: Release and diagnostic SD-card boot scripts
- `tests/`: C (ASan/UBSan) and Python unit tests
- [docs/BUILD_AND_VERIFY.md](docs/BUILD_AND_VERIFY.md): Build, verification, and packaging guide
- [docs/TF_UPDATE_FAILURE_ROOT_CAUSE.md](docs/TF_UPDATE_FAILURE_ROOT_CAUSE.md): Root cause of TF update lockouts & unified dual-mode design
- [docs/USB_RECOVERY_GUIDE.md](docs/USB_RECOVERY_GUIDE.md): SD-less USB low-level recovery guide
- [docs/REVERSE_ENGINEERING.md](docs/REVERSE_ENGINEERING.md) / [docs/4K30_INVESTIGATION.md](docs/4K30_INVESTIGATION.md) / [docs/DECISIONS_AND_DEAD_ENDS.md](docs/DECISIONS_AND_DEAD_ENDS.md): Reverse-engineering notes and architecture decisions
- [docs/PROVENANCE.md](docs/PROVENANCE.md): Upstream provenance and GPL-2.0 compliance

---

## Credits & License

- Camera-side UVC/UDC/toolchain foundation derived from Victor Torres's GPL-2.0 project [victor-torres/hero4-webcam](https://github.com/victor-torres/hero4-webcam) (commit `e6d150e89ec5a069451604de5a699010dccc0b67`).
- Camera Linux 3.8 kernel source based on [evilwombat/linux-hero4](https://github.com/evilwombat/linux-hero4) (commit `f30fd5bf6d6c003e8d46836aa0747b22e27497e2`).
- Licensed under the **GNU General Public License v2.0 (GPL-2.0)**. See [LICENSE](LICENSE) and [docs/PROVENANCE.md](docs/PROVENANCE.md).
