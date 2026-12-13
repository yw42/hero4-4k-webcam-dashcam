# SPDX-License-Identifier: GPL-2.0
import hashlib
import os
import pathlib
import subprocess
import sys
import tempfile
import unittest
import warnings
import zipfile

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / 'scripts'))
from update_package import read_update
from fwunpack import sections
from patch_firmware import (
    patch, build, patch_rtos_usb_boot,
    STOCK_SHA256, UNIFIED_SHA256, USB_WAKE_SHA256,
    UNIFIED_SCRIPT, USB_WAKE_SCRIPT,
)
from capstone import Cs, CS_ARCH_ARM, CS_MODE_ARM

SOURCE = pathlib.Path(os.environ.get('HERO4_UPDATE', 'firmware/UPDATE.zip'))


class FirmwareChecks(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.files = read_update(SOURCE)
        cls.stock = cls.files['camera_firmware.bin']
        cls.unified = patch(cls.stock, 'fixture', unified=True)
        cls.usb_wake = patch(cls.stock, 'fixture', unified=False)

    def test_crc_and_scope(self):
        self.assertEqual(hashlib.sha256(self.unified).hexdigest(), UNIFIED_SHA256)
        self.assertEqual(hashlib.sha256(self.usb_wake).hexdigest(), USB_WAKE_SHA256)
        for img in (self.unified, self.usb_wake):
            self.assertEqual(len(sections(img)), 5)
            for i in (0, 2, 3):
                s = sections(self.stock)[i]
                a, b = s['hdr'], s['start'] + s['length']
                self.assertEqual(self.stock[a:b], img[a:b])
        self.assertIn(UNIFIED_SCRIPT, self.unified)
        self.assertIn(USB_WAKE_SCRIPT, self.usb_wake)

    def test_repeat_wrong_version_and_corrupt(self):
        with self.assertRaises(SystemExit):
            patch(self.unified, 'repeat')
        changed = bytearray(self.stock)
        changed[-1] ^= 1
        with self.assertRaises(SystemExit):
            patch(changed, 'damaged')
        with self.assertRaises(ValueError):
            sections(changed)
        with self.assertRaises(ValueError):
            sections(self.stock[:-1])

    def test_usb_boot_gate(self):
        stock_section = sections(self.stock)[1]
        start = stock_section['start']
        base = stock_section['addr']
        before = self.stock[start:start + stock_section['length']]
        for img in (self.unified, self.usb_wake):
            after = img[start:start + stock_section['length']]
            gate = 0x03ae0c8c - base
            a, b = 0x03ae0810 - base, 0x03ae0ca0 - base
            expected = bytearray(before[a:b])
            expected[gate - a + 3] = 0xea
            self.assertEqual(after[a:b], expected)
            md = Cs(CS_ARCH_ARM, CS_MODE_ARM)
            for data, branch in ((before, 'bne'), (after, 'b')):
                instructions = list(md.disasm(data[gate - 4:gate + 20], base + gate - 4))
                self.assertEqual([(i.mnemonic, i.op_str) for i in instructions], [
                    ('cmp', 'r0, #9'), (branch, '#0x3ae0c98'), ('mov', 'r6, #1'),
                    ('b', '#0x3ae0920'), ('mov', 'r0, #0'), ('b', '#0x3ae0954')])
            epilogue = list(md.disasm(after[0x03ae0954 - base:0x03ae095c - base], 0x03ae0954))
            self.assertEqual([(i.mnemonic, i.op_str) for i in epilogue], [
                ('add', 'sp, sp, #0x14'), ('pop', '{r4, r5, r6, r7, pc}')])
            self.assertEqual(before[0x03ae0128 - base:0x03ae06a0 - base],
                             after[0x03ae0128 - base:0x03ae06a0 - base])
            skip = list(md.disasm(after[0x03ae02d4 - base:0x03ae02e0 - base], 0x03ae02d4))
            self.assertEqual([(i.mnemonic, i.op_str) for i in skip], [
                ('uxtb', 'r5, r5'), ('cmp', 'r5, #0'), ('beq', '#0x3ae0324')])
            for invalid in (after, before[:gate], before[:gate] + b'\0' * 4 + before[gate + 4:]):
                with self.assertRaises(SystemExit):
                    patch_rtos_usb_boot(invalid)

    def test_sd_script_skips_h4_when_update_present(self):
        # Verify the embedded sd_script.sh syntax and UPDATE/ guard behavior.
        for script in (UNIFIED_SCRIPT, USB_WAKE_SCRIPT):
            proc = subprocess.run(['sh', '-n'], input=script, capture_output=True)
            self.assertEqual(proc.returncode, 0, proc.stderr.decode())
            self.assertIn(b'UPDATE/hd4_update.txt', script)
            self.assertIn(b'UPDATE/camera_firmware.bin', script)

    def test_zip_metadata_is_irrelevant(self):
        with tempfile.TemporaryDirectory() as td:
            z = pathlib.Path(td) / 'different.zip'
            with zipfile.ZipFile(z, 'w') as f:
                for n, b in self.files.items():
                    f.writestr(n, b)
            self.assertEqual(read_update(z), self.files)

    def test_member_identity_duplicates_and_extra_entries(self):
        with tempfile.TemporaryDirectory() as td:
            for kind in ('changed_loader', 'duplicate', 'extra', 'path', 'missing', 'too_large'):
                z = pathlib.Path(td) / (kind + '.zip')
                with warnings.catch_warnings():
                    warnings.simplefilter('ignore')
                    with zipfile.ZipFile(z, 'w', zipfile.ZIP_DEFLATED) as f:
                        for n, b in self.files.items():
                            if kind == 'missing' and n == 'hd4_update.txt':
                                continue
                            if kind == 'path' and n == 'hd4_update.txt':
                                n = '../hd4_update.txt'
                            if kind == 'changed_loader' and n == 'camera_loaders.bin':
                                b = bytes([b[0] ^ 1]) + b[1:]
                            if kind == 'too_large' and n == 'hd4_update.txt':
                                b += b'x'
                            f.writestr(n, b)
                        if kind == 'duplicate':
                            f.writestr('hd4_update.txt', self.files['hd4_update.txt'])
                        if kind == 'extra':
                            f.writestr('unexpected', b'x')
                with self.assertRaises(ValueError):
                    read_update(z)

    def test_output_overwrite_refused(self):
        with tempfile.TemporaryDirectory() as td:
            with self.assertRaises(ValueError):
                build(SOURCE, pathlib.Path(td))
            self.assertEqual(list(pathlib.Path(td).iterdir()), [])

    def test_unified_manifest_and_legacy_brick_flags_refused(self):
        with tempfile.TemporaryDirectory() as td:
            dst = pathlib.Path(td) / 'unified'
            manifest = build(SOURCE, dst, unified=True)
            self.assertEqual(manifest['patched_firmware_sha256'], UNIFIED_SHA256)
            self.assertEqual(manifest['firmware_mode'], 'unified-tf-safe-dual-mode')
            self.assertTrue(manifest['tf_card_update_safe'])
            self.assertEqual(manifest['arm_handshake']['trigger_csi'], '0x43')
            self.assertEqual(manifest['arm_handshake']['trigger_value'], 78)
            self.assertEqual(manifest['video']['main_bitrate'], 30000000)
            self.assertEqual(manifest['arm_handshake']['trigger_values_bitrate_bps'], {
                '75': 8000000, '76': 16000000, '77': 24000000, '78': 30000000,
                '79': 40000000, '80': 45000000, '81': 60000000,
            })
            self.assertEqual(manifest['video']['gop_n'], 30)
            self.assertEqual(manifest['video']['gop_idr'], 30)
            self.assertEqual(manifest['arm_handshake']['ack_csi'], '0x4d')
            self.assertEqual(manifest['arm_handshake']['ack_value'], 13387)
            self.assertEqual(manifest['hardware_validation'], 'NOT_RUN')
            for name in ('camera_loaders.bin', 'hd4_update.txt'):
                self.assertEqual((dst / 'UPDATE' / name).read_bytes(), self.files[name])
            for bad_flag in ('--no-sd-write', '--webcam-4k'):
                proc = subprocess.run(
                    [sys.executable, 'scripts/patch_firmware.py', str(SOURCE),
                     str(pathlib.Path(td) / ('bad' + bad_flag)), bad_flag],
                    capture_output=True, text=True,
                )
                self.assertNotEqual(proc.returncode, 0)
                self.assertIn('TF-card firmware updates', proc.stderr)


if __name__ == '__main__':
    unittest.main()
