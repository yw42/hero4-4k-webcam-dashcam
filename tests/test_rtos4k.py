# SPDX-License-Identifier: GPL-2.0
import hashlib
import os
import pathlib
import struct
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / 'scripts'))
from capstone import Cs, CS_ARCH_ARM, CS_MODE_ARM
from rtos4k import (
    patch_unified, payload, BASE, CODE_START, CODE_END, G_4K_MODE_ADDR,
    TEST_BTREE_ADDR, CSI_DEEP_SLEEP_HOOK_ADDR, SD_WRITE_GATES, arm_branch,
)
from patch_firmware import patch, UNIFIED_SHA256, UNIFIED_SCRIPT
from update_package import read_update
from fwunpack import sections

SOURCE = pathlib.Path(os.environ.get('HERO4_UPDATE', 'firmware/UPDATE.zip'))


class UnifiedRTOSChecks(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.stock = read_update(SOURCE)['camera_firmware.bin']
        s = sections(cls.stock)[1]
        cls.rtos = cls.stock[s['start']:s['start'] + s['length']]
        cls.after = patch_unified(cls.rtos)

    def instructions(self, address, size):
        return [(i.mnemonic, i.op_str) for i in Cs(CS_ARCH_ARM, CS_MODE_ARM).disasm(
            self.after[address - BASE:address - BASE + size], address)]

    def test_exact_hooks_and_stock_boot_preservation(self):
        data, syms = payload()
        self.assertEqual(self.after[CODE_START - BASE:CODE_START - BASE + len(data)], data)
        # Dead UART test_btree entry cleanly returns -1.
        self.assertEqual(self.instructions(TEST_BTREE_ADDR, 8), [('mvn', 'r0, #0'), ('bx', 'lr')])
        # Volatile flag starts 0; 4K30 Wide tables remain stock at boot (mutated in RAM only on arm).
        self.assertEqual(self.after[G_4K_MODE_ADDR - BASE:G_4K_MODE_ADDR - BASE + 4], b'\x00\x00\x00\x00')
        self.assertEqual(self.after[0x402fea0 - BASE], 0x52)
        self.assertEqual(struct.unpack_from('<I', self.after, 0x3eec55c - BASE)[0], 60000000)
        self.assertEqual(struct.unpack_from('<I', self.after, 0x3eec580 - BASE)[0], 60000000)
        self.assertEqual(struct.unpack_from('<I', self.after, 0x3eec578 - BASE)[0], 15)
        self.assertEqual(struct.unpack_from('<I', self.after, 0x3eec58c - BASE)[0], 15)
        self.assertEqual(struct.unpack_from('<II', self.after, 0x3eec500 - BASE), (432, 240))

        # CSI 0x43 hook and all 5 runtime-gated SD write/erase entries.
        self.assertEqual(self.instructions(CSI_DEEP_SLEEP_HOOK_ADDR, 4),
                         [('bl', f"#{syms['hook_csi_deep_sleep']:#x}")])
        for address, _name, _before, sym in SD_WRITE_GATES:
            self.assertEqual(self.instructions(address, 4), [('b', f"#{syms[sym]:#x}")])
        # Stock SD read-sector implementation remains byte-for-byte untouched.
        self.assertEqual(self.rtos[0x039fa3b4 - BASE:0x039fa7e0 - BASE],
                         self.after[0x039fa3b4 - BASE:0x039fa7e0 - BASE])
        # Stock record_muxer_open body past +4 remains byte-for-byte untouched (dashcam works!).
        self.assertEqual(self.rtos[0x03a5f190 - BASE:0x03a5fd8c - BASE],
                         self.after[0x03a5f190 - BASE:0x03a5fd8c - BASE])

        # Recording / muxer / stream lifecycle runtime-gated hooks.
        self.assertEqual(self.instructions(0x3a60c34, 4), [('b', f"#{syms['gate_record_start']:#x}")])
        self.assertEqual(self.instructions(0x3a5f18c, 4), [('b', f"#{syms['gate_muxer_open']:#x}")])
        self.assertEqual(self.instructions(0x3a61218, 4), [('bl', f"#{syms['hook_stream_queue']:#x}")])
        self.assertEqual(self.instructions(0x3a61314, 4), [('bl', f"#{syms['hook_stream_enc_mask']:#x}")])
        self.assertEqual(self.instructions(0x3a61320, 4), [('bl', f"#{syms['hook_start_checked']:#x}")])
        self.assertEqual(self.instructions(0x3a61324, 12),
                         [('cmp', 'r0, #0'), ('bne', '#0x3a61348'), ('mov', 'r0, r0')])
        self.assertEqual(self.instructions(0x3a61620, 4), [('b', f"#{syms['gate_stream_stop']:#x}")])
        self.assertEqual(self.instructions(0x3a628c0, 4), [('bl', f"#{syms['hook_ts_stream_cmp']:#x}")])
        for address, sym in (
            (0x3a628d4, 'hook_load_ts_r0'),
            (0x3a628f8, 'hook_load_ts_r1'),
            (0x3a6290c, 'hook_load_ts_r0'),
            (0x3a6291c, 'hook_load_ts_r0'),
        ):
            self.assertEqual(self.instructions(address, 4), [('bl', f"#{syms[sym]:#x}")])

        # Every single byte outside the reviewed patch spans is untouched.
        spans = [
            (CODE_START, CODE_END),
            (TEST_BTREE_ADDR, TEST_BTREE_ADDR + 8),
            (CSI_DEEP_SLEEP_HOOK_ADDR, CSI_DEEP_SLEEP_HOOK_ADDR + 4),
            (0x3a60c34, 0x3a60c38),
            (0x3a5f18c, 0x3a5f190),
            (0x3a61218, 0x3a6121c),
            (0x3a61314, 0x3a61318),
            (0x3a61320, 0x3a61330),
            (0x3a61620, 0x3a61624),
            (0x3a628c0, 0x3a628c4),
            (0x3a628d4, 0x3a628d8),
            (0x3a628f8, 0x3a628fc),
            (0x3a6290c, 0x3a62910),
            (0x3a6291c, 0x3a62920),
        ] + [(addr, addr + 4) for addr, _, _, _ in SD_WRITE_GATES]
        expected = bytearray(self.rtos)
        for a, b in spans:
            expected[a - BASE:b - BASE] = self.after[a - BASE:b - BASE]
        self.assertEqual(self.after, expected)

    def test_refuse_repeated_or_mismatched_input(self):
        with self.assertRaises(ValueError):
            patch_unified(self.after)
        bad = bytearray(self.rtos)
        bad[CODE_START - BASE] ^= 1
        with self.assertRaises(ValueError):
            patch_unified(bad)
        bad = bytearray(self.rtos)
        bad[G_4K_MODE_ADDR - BASE] = 1
        with self.assertRaises(ValueError):
            patch_unified(bad)
        bad = bytearray(self.rtos)
        bad[0x402fea0 - BASE] = 63
        with self.assertRaises(ValueError):
            patch_unified(bad)
        for addr, _, _, _ in SD_WRITE_GATES:
            bad = bytearray(self.rtos)
            bad[addr - BASE] ^= 1
            with self.assertRaises(ValueError):
                patch_unified(bad)
        with self.assertRaises(ValueError):
            arm_branch(0, 3)
        with self.assertRaises(ValueError):
            arm_branch(0, 1 << 27)

    def test_unified_firmware_preserves_other_partitions_and_mounts_safely(self):
        fw = patch(self.stock, 'fixture', unified=True)
        self.assertEqual(hashlib.sha256(fw).hexdigest(), UNIFIED_SHA256)
        parts = sections(fw)
        self.assertEqual(len(parts), 5)
        for i in (0, 2, 3):
            s = parts[i]
            a, b = s['hdr'], s['start'] + s['length']
            self.assertEqual(fw[a:b], self.stock[a:b])
        self.assertIn(UNIFIED_SCRIPT, fw)


if __name__ == '__main__':
    unittest.main()
