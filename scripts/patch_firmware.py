#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Build an offline test patch from exact HERO4 Black v05.00.00 member bytes.

Default (--unified): builds a single TF-card-update-safe dual-mode firmware:
  - USB1 auto-wake normal boot (works for both dashcam and webcam).
  - SD mount hook skips h4.sh whenever UPDATE/ is present on the card so
    TF-card firmware updates and HIBER:1 snapshots run cleanly untouched.
  - Boot default is 100% stock SD write/record behavior (TF updates, dashcam
    loop recording, photos, and delete all work normally).
  - Linux webcam mode arms runtime-gated 4K no-SD-write mode via CSI 0x43=75..81
    (safe tiers 8/16/24/30 Mbps, default 78 = 30 Mbps, N=30 GOP / 1 IDR per 30 frames;
    40/45/60 Mbps exceed the 38.38 Mbps single-core RPMSG drain ceiling)
    -> ACK CSI 0x4d=13387 and verifies RTOS ACK CSI 0x4d=13387 before streaming native
    3840x2160p29.97 primary H.264 to memory TS over UVC bulk with all 5 RTOS SD
    write/erase primitives and video recording rejected. Resets on every reboot/power-off.

Optional (--usb-wake-only): minimal USB1 auto-wake + idle1080 + UPDATE/-safe
SD mount hook without the 4K RTOS payload.

Unconditional boot-time SD write blocking (--no-sd-write / legacy --webcam-4k)
is intentionally removed because it breaks RTOS TF-card firmware updates
(fwsm.c / updfile.c / PrFILE2 exFAT VolumeDirty). See docs/TF_UPDATE_FAILURE_ROOT_CAUSE.md.
No loader, kernel, DSP image or internal-install changes.
"""
import argparse
import hashlib
import pathlib
import struct
import sys
import zlib
import json
import os
import tempfile
from update_package import read_update

from lzallright import LZOCompressor

sys.path.insert(0, str(pathlib.Path(__file__).parent))
from fwunpack import GLOBAL_HEADER_SIZE, SECTION_HEADER_SIZE, sections  # noqa: E402

UBIFS_MAGIC = struct.pack("<I", 0x06101831)
CH_SIZE = 24          # common header
DATA_HDR = 48         # common header + key + size + compr_type + pad
INO_NODE, DATA_NODE = 0, 1
COMPR_NONE, COMPR_LZO = 0, 1
INO_SIZE_OFF = CH_SIZE + 16 + 8   # after key and creat_sqnum

# Official HD4.02 v05.00.00 camera_firmware.bin SHA256.
STOCK_SHA256 = "f1be2cce699691cd1cd7754cad51b82fdb0c99c036a913bc11024454ec5e29c1"
# Reproducible outputs of this script (offline verified only, hardware unverified).
UNIFIED_SHA256 = "a63e5845c9315d139cda4868be3e170d1ecdd6fa615042f6c6f51d25db056e90"
USB_WAKE_SHA256 = "01e2cd9f58102ceb39508d825f34eb96a948618ace9d6521ec7fe6360571e9ed"

ORIGINAL_MARK = b"#This script is used to mount/umount sd card in ambafs."
HOOK = b"h4.sh"

# Safe mount hook: skip h4.sh whenever UPDATE/ firmware files exist on the card,
# preventing any interference during TF-card updates or HIBER:1 snapshot capture.
USB_WAKE_SCRIPT = b"""#!/bin/sh
if [ "$1" = "mount" ]; then
mount | grep -q "$3 on $2 type $4" || mount -t $4 $3 $2
if [ ! -e "$2/UPDATE/hd4_update.txt" ] && [ ! -e "$2/UPDATE/camera_firmware.bin" ]; then
[ -f "$2/h4.sh" ] && sh "$2/h4.sh" &
fi
fi
if [ "$1" = "umount" ]; then
umount "$2"
fi
"""

UNIFIED_SCRIPT = b"""#!/bin/sh
if [ "$1" = "mount" ]; then
mount | grep -q "$3 on $2 type $4" || mount -t $4 $3 $2
echo 1 > /tmp/hero4-fw-unified
if [ ! -e "$2/UPDATE/hd4_update.txt" ] && [ ! -e "$2/UPDATE/camera_firmware.bin" ]; then
[ -f "$2/h4.sh" ] && sh "$2/h4.sh" &
fi
fi
if [ "$1" = "umount" ]; then
umount "$2"
fi
"""


def node_crc(node):
    return zlib.crc32(node[8:]) ^ 0xFFFFFFFF


def nodes(img):
    pos = 0
    while (pos := img.find(UBIFS_MAGIC, pos)) != -1:
        crc, _sqnum, length, ntype = struct.unpack_from("<IQIB", img, pos + 4)
        if CH_SIZE <= length <= 8192 and node_crc(img[pos:pos + length]) == crc:
            yield pos, length, ntype
            pos += length
        else:
            pos += 4


def sd_script(original):
    return USB_WAKE_SCRIPT


def patch_ubifs(img, mark=ORIGINAL_MARK, make=sd_script):
    img = bytearray(img)
    data_hits, inodes = [], {}
    for pos, length, ntype in nodes(bytes(img)):
        inum = struct.unpack_from("<I", img, pos + CH_SIZE)[0]
        if ntype == INO_NODE:
            inodes.setdefault(inum, []).append(pos)
        elif ntype == DATA_NODE:
            size, compr = struct.unpack_from("<IH", img, pos + CH_SIZE + 16)
            payload = bytes(img[pos + DATA_HDR:pos + length])
            if compr == COMPR_LZO:
                payload = bytes(LZOCompressor.decompress(payload, size))
            elif compr != COMPR_NONE:
                continue
            if mark in payload:
                data_hits.append((pos, length, inum, payload))

    if len(data_hits) != 1:
        sys.exit(f"expected exactly one data node with {mark!r}, found {len(data_hits)}")
    pos, length, inum, original = data_hits[0]
    if len(inodes.get(inum, [])) != 1:
        sys.exit(f"expected exactly one inode node for inode {inum}")
    ipos = inodes[inum][0]
    isize = struct.unpack_from("<Q", img, ipos + INO_SIZE_OFF)[0]
    if isize != len(original):
        sys.exit(f"inode size {isize} != data size {len(original)}: file spans several nodes")

    room = length - DATA_HDR
    script = make(original)
    if len(script) > room:
        sys.exit(f"new script is {len(script)} bytes, only {room} fit")
    new = script + b"\n" * (room - len(script))

    struct.pack_into("<IH", img, pos + CH_SIZE + 16, room, COMPR_NONE)
    img[pos + DATA_HDR:pos + length] = new
    struct.pack_into("<I", img, pos + 4, node_crc(img[pos:pos + length]))

    ilen = struct.unpack_from("<I", img, ipos + 16)[0]
    struct.pack_into("<Q", img, ipos + INO_SIZE_OFF, room)
    struct.pack_into("<I", img, ipos + 4, node_crc(img[ipos:ipos + ilen]))

    print(f"inode {inum}: data node @{pos:#x} ({len(original)} -> {room} bytes, stored raw), "
          f"inode node @{ipos:#x}")
    return bytes(img)


# RTOS (section 1) video mode table of v05.00.00: 229 pointers to 0x13c-byte entries.
RTOS_BASE = 0x03300000
MODE_TABLE, MODE_COUNT = 0x04054158, 229
MAIN_SIZE = 0xC4               # main encoder width, height
MAIN_BITRATE = 0xCC
MAIN_RATE = 0xD4               # time scale, ticks per frame
DSP_SEC_SIZE = 0x70            # secondary buffer width, height
ENC_SEC_SIZE = 0x100           # secondary encoder width, height
SEC_FROM, SEC_TO = (848, 480), (1920, 1080)
IDLE_ENTRY = 62             # idle (not recording) SuperView 30 preview
IDLE_ADDR = 0x03EF1118
IDLE_BITRATE = 500_000
IDLE_RATE = (90000, 3003)   # 29.97 fps

USB_BOOT_GATE = 0x03AE0C8C
USB_BOOT_BEFORE = bytes.fromhex("0100001a")  # bne 0x03ae0c98
USB_BOOT_AFTER = bytes.fromhex("010000ea")   # b   0x03ae0c98


def patch_rtos_usb_boot(img):
    offset = USB_BOOT_GATE - RTOS_BASE
    if img[offset:offset + 4] != USB_BOOT_BEFORE:
        sys.exit("USB boot gate is not the expected v05.00.00 instruction")
    # Only reason 9 falls through here; return false to skip both silent-boot stages.
    img = bytearray(img)
    img[offset:offset + 4] = USB_BOOT_AFTER
    print(f"rtos: USB1 inserted uses normal boot at {USB_BOOT_GATE:#x}")
    return bytes(img)


def patch_rtos_idle(img):
    img = bytearray(img)
    u32 = lambda addr: struct.unpack_from("<I", img, addr - RTOS_BASE)[0]
    e = u32(MODE_TABLE + 4 * IDLE_ENTRY)
    main = (u32(e + MAIN_SIZE), u32(e + MAIN_SIZE + 4))
    bitrate = u32(e + MAIN_BITRATE)
    rate = (u32(e + MAIN_RATE), u32(e + MAIN_RATE + 4))
    dsp = (u32(e + DSP_SEC_SIZE), u32(e + DSP_SEC_SIZE + 4))
    enc = (u32(e + ENC_SEC_SIZE), u32(e + ENC_SEC_SIZE + 4))
    if not (e == IDLE_ADDR and main == (1920, 1080) and bitrate == IDLE_BITRATE
            and rate == IDLE_RATE and dsp == SEC_FROM and enc == SEC_FROM):
        sys.exit(f"entry {IDLE_ENTRY} is not the expected idle 1080p30 preview "
                 f"(addr {e:#x}, main {main}, bitrate {bitrate}, rate {rate}, dsp {dsp}, enc {enc})")
    for off in (DSP_SEC_SIZE, ENC_SEC_SIZE):
        struct.pack_into("<II", img, e + off - RTOS_BASE, *SEC_TO)
    print(f"rtos: idle secondary {SEC_TO[0]}x{SEC_TO[1]} in mode {IDLE_ENTRY}@{rate[0] / rate[1]:.2f}")
    return bytes(img)


def patch(fw, name, *, unified=True):
    fw = bytearray(fw)
    digest = hashlib.sha256(fw).hexdigest()
    if digest != STOCK_SHA256:
        sys.exit(f"{name} is not the official v05.00.00 camera_firmware.bin "
                 f"(sha256 {digest}, expected {STOCK_SHA256})")

    parts = sections(bytes(fw))
    rtos = [s for s in parts if s["addr"] == RTOS_BASE]
    if len(rtos) != 1:
        sys.exit("could not find the RTOS section")
    s = rtos[0]
    start, end = s["start"], s["start"] + s["length"]
    fw[start:end] = patch_rtos_usb_boot(patch_rtos_idle(bytes(fw[start:end])))
    if unified:
        from rtos4k import patch_unified
        fw[start:end] = patch_unified(bytes(fw[start:end]))
    struct.pack_into("<I", fw, start - SECTION_HEADER_SIZE, zlib.crc32(fw[start:end]))

    ubi = [s for s in parts if fw[s["start"]:s["start"] + 4] == b"UBI#"]
    if len(ubi) != 1:
        sys.exit("could not find the UBI section")
    s = ubi[0]
    start, end = s["start"], s["start"] + s["length"]
    if HOOK in fw[start:end] and ORIGINAL_MARK not in fw[start:end]:
        sys.exit("image looks already patched")

    fw[start:end] = patch_ubifs(
        bytes(fw[start:end]),
        make=(lambda _: UNIFIED_SCRIPT) if unified else sd_script,
    )
    struct.pack_into("<I", fw, start - SECTION_HEADER_SIZE, zlib.crc32(fw[start:end]))
    struct.pack_into("<I", fw, 0, zlib.crc32(fw[GLOBAL_HEADER_SIZE:]))
    expected = UNIFIED_SHA256 if unified else USB_WAKE_SHA256
    actual = hashlib.sha256(fw).hexdigest()
    if expected is not None and actual != expected:
        sys.exit(f"patched image {actual} differs from reviewed {expected}; not writing it")
    return bytes(fw)


def changed_ranges(before, after):
    if len(before) != len(after):
        raise ValueError("patch must preserve image length")
    ranges = []
    start = None
    for i, (a, b) in enumerate(zip(before, after)):
        if a != b and start is None:
            start = i
        if a == b and start is not None:
            ranges.append(dict(offset=start, length=i - start))
            start = None
    if start is not None:
        ranges.append(dict(offset=start, length=len(before) - start))
    return ranges


def build(src, dst, *, unified=True):
    if dst.exists():
        raise ValueError("destination already exists; choose a new output directory")
    files = read_update(src)
    stock = files["camera_firmware.bin"]
    patched = patch(stock, str(src), unified=unified)
    parts = sections(patched)
    if len(parts) != 5:
        raise ValueError("invalid patched section count")
    for i in (0, 2, 3):
        s = parts[i]
        a, b = s["hdr"], s["start"] + s["length"]
        if stock[a:b] != patched[a:b]:
            raise ValueError("unrelated partition changed")
    files["camera_firmware.bin"] = patched
    manifest = {
        "firmware_mode": "unified-tf-safe-dual-mode" if unified else "usb-wake-only",
        "tf_card_update_safe": True,
        "input_zip_sha256": hashlib.sha256(src.read_bytes()).hexdigest(),
        "stock_firmware_sha256": STOCK_SHA256,
        "patched_firmware_sha256": hashlib.sha256(patched).hexdigest(),
        "loader_unchanged": True,
        "global_and_section_crcs": "verified",
        "usb_auto_wake": "USB1_NORMAL_BOOT_PATCHED_HARDWARE_UNVERIFIED",
        "usb_boot_gate": {
            "address": hex(USB_BOOT_GATE),
            "boot_reason": 9,
            "before": USB_BOOT_BEFORE.hex(),
            "after": USB_BOOT_AFTER.hex(),
            "sd_config_required": False,
        },
        "update_guard": "sd_script.sh skips h4.sh when UPDATE/hd4_update.txt or UPDATE/camera_firmware.bin exists",
        "hardware_validation": "NOT_RUN",
        "changed_ranges": changed_ranges(stock, patched),
        "members": {n: hashlib.sha256(d).hexdigest() for n, d in files.items()},
    }
    if unified:
        from rtos4k import (
            PAYLOAD_SHA256, G_4K_MODE_ADDR, SD_WRITE_GATES,
            CSI_ARM_KEY, CSI_ARM_VALUE, CSI_ARM_VALUES, CSI_ACK_KEY, CSI_ACK_VALUE,
        )
        manifest.update({
            "sd_write_policy": "RUNTIME_ARMED_ONLY_IN_4K_WEBCAM_MODE_HARDWARE_UNVERIFIED",
            "sd_write_boot_default": "STOCK_READ_WRITE_FOR_TF_UPDATES_AND_DASHCAM",
            "sd_write_gates": [
                {"address": hex(a), "name": n, "before": b, "trampoline": sym}
                for a, n, b, sym in SD_WRITE_GATES
            ],
            "arm_handshake": {
                "flag_addr": hex(G_4K_MODE_ADDR),
                "trigger_csi": hex(CSI_ARM_KEY),
                "trigger_value": CSI_ARM_VALUE,
                "trigger_values_bitrate_bps": {
                    str(v): b for v, b in zip(
                        CSI_ARM_VALUES,
                        (8000000, 16000000, 24000000, 30000000, 40000000, 45000000, 60000000),
                    )
                },
                "ack_csi": hex(CSI_ACK_KEY),
                "ack_value": CSI_ACK_VALUE,
                "resets_on_reboot": True,
            },
            "usb_4k30": "RUNTIME_ARMED_PRIMARY_TS_HARDWARE_UNVERIFIED",
            "video": {
                "width": 3840, "height": 2160,
                "fps_num": 30000, "fps_den": 1001,
                "gop_n": 30, "gop_idr": 30,
                "main_bitrate": 30000000,
                "main_bitrate_selectable": [8000000, 16000000, 24000000, 30000000, 40000000, 45000000, 60000000],
                "ts_stream_id": 0,
            },
            "rtos_payload_sha256": PAYLOAD_SHA256,
            "runtime_capability_marker": "/tmp/hero4-fw-unified",
            "runtime_armed_marker": "/tmp/hero4-4k-no-sd",
            "limitations": [
                "unified runtime-armed 4K and dashcam paths are offline verified only, not yet hardware tested",
                "4K idle sensor/DSP startup and sustained USB bandwidth/latency not yet hardware measured",
                "SPS/PTS gate refuses mismatched video; no SD recording fallback in 4K mode",
            ],
        })
    dst.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=dst.parent) as temp:
        stage = pathlib.Path(temp) / "output"
        (stage / "UPDATE").mkdir(parents=True)
        for n, data in files.items():
            (stage / "UPDATE" / n).write_bytes(data)
        (stage / "patch-manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
        os.rename(stage, dst)
    return manifest


def main():
    p = argparse.ArgumentParser(
        description="Build an OFFLINE TEST firmware package; never flash it automatically"
    )
    p.add_argument("src", type=pathlib.Path, help="stock UPDATE.zip")
    p.add_argument("dst", type=pathlib.Path, help="new output directory")
    p.add_argument(
        "--usb-wake-only",
        action="store_true",
        help="Build minimal USB1 auto-wake + UPDATE/-safe hook without the 4K RTOS payload",
    )
    p.add_argument(
        "--no-sd-write",
        action="store_true",
        help=argparse.SUPPRESS,
    )
    p.add_argument(
        "--webcam-4k",
        action="store_true",
        help=argparse.SUPPRESS,
    )
    args = p.parse_args()
    if args.no_sd_write or args.webcam_4k:
        sys.exit(
            "ERROR: unconditional boot-time SD write blocking (--no-sd-write / legacy --webcam-4k) "
            "breaks TF-card firmware updates and dashcam mode (see docs/TF_UPDATE_FAILURE_ROOT_CAUSE.md). "
            "Run without those flags to build the unified TF-safe dual-mode firmware instead."
        )
    manifest = build(args.src, args.dst, unified=not args.usb_wake_only)
    print(json.dumps({k: v for k, v in manifest.items() if k != "changed_ranges"}, indent=2))


if __name__ == "__main__":
    main()
