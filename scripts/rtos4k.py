#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Exact v05.00.00 runtime-armed dual-mode 4K + no-SD-write RTOS patcher.

Build src/rtos4k first (scripts/build_rtos4k.sh).

At boot and on hibernation resume, g_4k_mode (0x040e4f00) is 0:
  - All 5 SD write/erase primitives, frw_mft_video_record_start,
    record_muxer_open, frw_mft_video_stream_start/stop, write_frame_to_muxer,
    and all video/bitrate tables behave identically to stock v05.00.00.
  - TF-card UPDATE/ flashing, dashcam loop recording, photos, and in-camera
    delete remain fully functional.

When Linux webcam mode sends CSI 0x43 = 75..81 (0x4b..0x51 for 8/16/24/30/40/45/60 Mbps;
default 78 = 30 Mbps in webcam.sh; 40+ exceeds the 38.38 Mbps single-core RPMSG drain ceiling),
hook_csi_deep_sleep calls arm_4k_mode(code), which
updates 4K30 Wide idle/bitrate/GOP-N(15->30) entries in RW .data, latches g_4k_mode = 1
(until power-off/reboot), and sends CSI 0x4d = 0x344b (13387) ACK back to
Linux. While armed, all 5 SD write/erase primitives and
frw_mft_video_record_start immediately return -1, and streaming routes native
3840x2160p29.97 H.264 primary encoder output to memory TS only.

This never runs code on a camera or advertises hardware validation.
"""
import hashlib
import pathlib
import struct
from elftools.elf.elffile import ELFFile

BASE = 0x03300000
CODE_START, CODE_END = 0x03A1C6A8, 0x03A1CEA0
OLD_SLOT_SHA256 = "ac1a6188061d505dc2880922dacc8d4e9808c340a3d5f15dafd86bca32802a61"
PAYLOAD_SHA256 = "a60d8fa6e1ce7f726a1277022ba4c1a0bf26f4ac7807803d695b022519d1c8f9"

G_4K_MODE_ADDR = 0x040E4F00
TEST_BTREE_ADDR = 0x03A1CF20
CSI_DEEP_SLEEP_HOOK_ADDR = 0x03A6F304
CSI_ARM_KEY = 0x43
CSI_ARM_VALUE = 0x4E      # 78 = 30 Mbps default (safe tiers 75..78 = 8/16/24/30M; 79..81 = 40/45/60M experimental, N=30 GOP)
CSI_ARM_VALUES = (0x4B, 0x4C, 0x4D, 0x4E, 0x4F, 0x50, 0x51)
CSI_ACK_KEY = 0x4D        # CSI_DEBUG_TESTFLAGS (numeric, non-persistent)
CSI_ACK_VALUE = 0x344B    # 13387 ('4K')

SD_WRITE_GATES = (
    (0x039FA7E0, "AmbaSD_WriteSector", "fd4f2de910d04de2", "gate_sd_write_sector"),
    (0x039FA258, "AmbaSD_Erase", "f84f2de90040b0e1", "gate_sd_erase"),
    (0x039F75C8, "AmbaSD_WriteSingleBlock", "f04f2de964d04de2", "gate_sd_write_single"),
    (0x039F7A10, "AmbaSD_WriteMultipleBlock", "f84f2de990d04de2", "gate_sd_write_multi"),
    (0x039F8CAC, "SD_CMD38_erase", "f04f2de964d04de2", "gate_sd_cmd38_erase"),
)

REQUIRED_SYMBOLS = (
    "nofile_open",
    "arm_4k_mode",
    "start_checked",
    "hook_start_checked",
    "stop_checked",
    "hook_csi_deep_sleep",
    "gate_sd_write_sector",
    "gate_sd_erase",
    "gate_sd_write_single",
    "gate_sd_write_multi",
    "gate_sd_cmd38_erase",
    "gate_record_start",
    "gate_muxer_open",
    "gate_stream_stop",
    "hook_stream_queue",
    "hook_stream_enc_mask",
    "hook_ts_stream_cmp",
    "hook_load_ts_r0",
    "hook_load_ts_r1",
)


def arm_branch(address, target, *, link=False, condition=14):
    delta = target - address - 8
    if delta % 4 or not -(1 << 25) <= delta < (1 << 25):
        raise ValueError("invalid ARM branch")
    return struct.pack('<I', condition << 28 | (0x0b000000 if link else 0x0a000000) |
                       ((delta >> 2) & 0xffffff))


def payload():
    root = pathlib.Path(__file__).resolve().parents[1]
    path = root / 'build/rtos4k/stream.elf'
    with path.open('rb') as f:
        elf = ELFFile(f)
        if elf['e_machine'] != 'EM_ARM' or elf['e_type'] != 'ET_EXEC' or not elf.little_endian:
            raise ValueError('not an ARM executable payload')
        sec = elf.get_section_by_name('.text')
        symbols = {s.name: s['st_value'] for s in elf.get_section_by_name('.symtab').iter_symbols()}
        if sec['sh_addr'] != CODE_START or elf['e_entry'] != CODE_START or symbols.get('nofile_open') != CODE_START:
            raise ValueError('wrong payload entry')
        data = sec.data()
    if hashlib.sha256(data).hexdigest() != PAYLOAD_SHA256 or len(data) > CODE_END - CODE_START:
        raise ValueError('payload differs from the reviewed build; rebuild/review before patching')
    for name in REQUIRED_SYMBOLS:
        addr = symbols.get(name)
        if addr is None or not CODE_START <= addr < CODE_START + len(data) or addr % 4:
            raise ValueError(f'invalid payload hook address for {name}')
    return data, symbols


def patch_unified(img):
    """Apply runtime-armed dual-mode (stock/dashcam/update + 4K no-SD-write) hooks to RTOS."""
    data, symbols = payload()
    img = bytearray(img)

    def expect(address, expected):
        offset = address - BASE
        if offset < 0 or offset + len(expected) > len(img) or bytes(img[offset:offset + len(expected)]) != expected:
            raise ValueError(f'unexpected stock bytes at {address:#x}')

    def replace(address, before, after):
        if len(before) != len(after):
            raise ValueError(f'replacement length mismatch at {address:#x}')
        expect(address, before)
        offset = address - BASE
        img[offset:offset + len(after)] = after

    # Verify isolated UART test_btree helper slot before installing payload.
    a, b = CODE_START - BASE, CODE_END - BASE
    if hashlib.sha256(img[a:b]).hexdigest() != OLD_SLOT_SHA256:
        raise ValueError('unexpected retired test_btree code slot')

    # Verify volatile RAM flag slot and RW .data 4K tables are untouched stock
    # (mutated in RAM only when arm_4k_mode() runs, never statically in flash).
    expect(G_4K_MODE_ADDR, b'\x00\x00\x00\x00')
    expect(0x0402FE9C, bytes.fromhex('01080000526e0001'))
    expect(0x03EEC490 + 0xCC, struct.pack('<I', 60000000))
    expect(0x03EEC490 + 0xF0, struct.pack('<I', 60000000))

    # Install payload into retired test_btree helper slot and trap padding.
    img[a:b] = data + bytes.fromhex('f000f0e7') * ((b - a - len(data)) // 4)
    # Disable dead UART test_btree entry so overwritten helpers can never be called.
    replace(TEST_BTREE_ADDR, bytes.fromhex('10402de920d04de2'), bytes.fromhex('0000e0e31eff2fe1'))

    # Hook CSI 0x43 callback to arm 4K no-SD-write mode on value 0x4b (75).
    replace(CSI_DEEP_SLEEP_HOOK_ADDR, bytes.fromhex('d000d4e1'),
            arm_branch(CSI_DEEP_SLEEP_HOOK_ADDR, symbols['hook_csi_deep_sleep'], link=True))

    # Runtime-gated SD write/erase entries: stock at boot, reject (-1) when armed.
    for address, _name, before_hex, sym in SD_WRITE_GATES:
        before = bytes.fromhex(before_hex)
        expect(address, before)
        replace(address, before[:4], arm_branch(address, symbols[sym]))

    # Runtime-gated recording / muxer / stream lifecycle hooks.
    expect(0x03A60C34, bytes.fromhex('70402de920d04de2'))
    replace(0x03A60C34, bytes.fromhex('70402de9'), arm_branch(0x03A60C34, symbols['gate_record_start']))

    expect(0x03A5F18C, bytes.fromhex('f04f2de934d04de2'))
    replace(0x03A5F18C, bytes.fromhex('f04f2de9'), arm_branch(0x03A5F18C, symbols['gate_muxer_open']))

    replace(0x03A61218, bytes.fromhex('0010a0e3'),
            arm_branch(0x03A61218, symbols['hook_stream_queue'], link=True))
    replace(0x03A61314, bytes.fromhex('0220a0e3'),
            arm_branch(0x03A61314, symbols['hook_stream_enc_mask'], link=True))
    replace(0x03A61320, bytes.fromhex('95fcffeb'),
            arm_branch(0x03A61320, symbols['hook_start_checked'], link=True))
    replace(0x03A61324, bytes.fromhex('9c1a9fe5200f9fe57a9ffbeb'),
            bytes.fromhex('000050e3') + arm_branch(0x03A61328, 0x03A61348, condition=1) + bytes.fromhex('0000a0e1'))
    replace(0x03A61620, bytes.fromhex('10402de9'), arm_branch(0x03A61620, symbols['gate_stream_stop']))

    replace(0x03A628C0, bytes.fromhex('010055e3'),
            arm_branch(0x03A628C0, symbols['hook_ts_stream_cmp'], link=True))
    for address, sym in (
        (0x03A628D4, 'hook_load_ts_r0'),
        (0x03A628F8, 'hook_load_ts_r1'),
        (0x03A6290C, 'hook_load_ts_r0'),
        (0x03A6291C, 'hook_load_ts_r0'),
    ):
        reg = 1 if sym.endswith('r1') else 0
        replace(address, struct.pack('<I', 0xe592004c | reg << 12),
                arm_branch(address, symbols[sym], link=True))

    return bytes(img)


# Backwards-compatible alias for tests/scripts importing patch_primary
patch_primary = patch_unified
