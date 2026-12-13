# SPDX-License-Identifier: GPL-2.0
import pathlib
import subprocess
import tempfile
import time
import unittest

SCRIPT = pathlib.Path('sdcard/h4.sh').read_text()
DIAG_SCRIPT = pathlib.Path('sdcard-diag/h4.sh').read_text()


class DispatchChecks(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = pathlib.Path(self.tmp.name)
        self.card = self.root / 'card'
        self.card.mkdir()
        (self.card / 'h4').mkdir()
        self.ram = self.root / 'ram'
        self.ram.mkdir()
        (self.card / 'h4.sh').write_text(SCRIPT.replace('/tmp/', str(self.ram) + '/'))
        (self.card / 'h4-diag.sh').write_text(DIAG_SCRIPT.replace('/tmp/', str(self.ram) + '/'))
        for name, command in [('h4csi', 'csi'), ('h4dash', 'dashcam'), ('h4uvc', 'uvc')]:
            p = self.card / 'h4' / name
            p.write_text(f'#!/bin/sh\necho {command} >> "{self.root}/trace"\n' + ('sleep 1\n' if name == 'h4dash' else ''))
        (self.card / 'h4' / 'webcam.sh').write_text(
            f'#!/bin/sh\necho "webcam log=$H4DIAG_LOG" >> "{self.root}/trace"\n'
        )

    def tearDown(self):
        self.tmp.cleanup()

    def run_dispatch(self, script='h4.sh'):
        return subprocess.run(['sh', str(self.card / script)], check=True)

    def test_missing_invalid_config_has_no_effect_and_diag_never_writes_sd(self):
        self.run_dispatch()
        self.assertEqual(list(self.ram.iterdir()), [])
        self.run_dispatch('h4-diag.sh')
        self.assertFalse((self.card / 'h4-diag.log').exists())
        self.assertTrue((self.ram / 'hero4-diag.log').exists())
        invalid_bytes = (
            b'', b'bogus', b'webcam\ndashcam', b'webcam; touch bad', b' webcam',
            b'webcam ', b'webcam\r\n', b'webcam\n\n', b'\xef\xbb\xbfwebcam\n',
            b'dashcam\r\n', b'dashcam\n\n', b'\ndashcam',
        )
        for raw in invalid_bytes:
            (self.card / 'hero4-mode').write_bytes(raw)
            self.run_dispatch('h4.sh')
            self.run_dispatch('h4-diag.sh')
            self.assertFalse((self.card / 'h4-diag.log').exists(), f'wrote SD for {raw!r}')
        self.assertFalse((self.root / 'trace').exists())

    def test_diag_never_writes_sd_in_webcam_even_without_unified_marker(self):
        # Neither hero4-fw-unified nor hero4-4k-no-sd exists: diag MUST still log only to RAM.
        (self.card / 'hero4-mode').write_bytes(b'webcam\n')
        self.run_dispatch('h4-diag.sh')
        self.assertFalse((self.card / 'h4-diag.log').exists())
        self.assertTrue((self.ram / 'hero4-diag.log').exists())
        self.assertIn(f'webcam log={self.ram}/hero4-diag.log', (self.root / 'trace').read_text())

    def test_each_mode_exclusive_and_no_stale_ram(self):
        for raw in (b'dashcam', b'webcam\n', b'dashcam\n'):
            (self.card / 'hero4-mode').write_bytes(raw)
            self.run_dispatch()
        self.assertEqual((self.root / 'trace').read_text().splitlines(), ['dashcam', 'webcam log=', 'dashcam'])
        self.assertFalse((self.ram / 'hero4-mode.lock').exists())

    def test_repeated_mount_does_not_duplicate_daemon(self):
        (self.card / 'hero4-mode').write_text('dashcam\n')
        proc = subprocess.Popen(['sh', str(self.card / 'h4.sh')])
        for _ in range(100):
            if (self.root / 'trace').exists() and 'dashcam' in (self.root / 'trace').read_text():
                break
            time.sleep(.01)
        self.run_dispatch()
        self.assertEqual(proc.wait(timeout=5), 0)
        self.assertEqual((self.root / 'trace').read_text().splitlines(), ['dashcam'])

    def test_update_folder_skips_dispatch_and_writes_nothing(self):
        (self.card / 'hero4-mode').write_text('dashcam\n')
        upd = self.card / 'UPDATE'
        upd.mkdir()
        for fname in ('hd4_update.txt', 'camera_firmware.bin'):
            (upd / fname).write_text('test')
            for script in ('h4.sh', 'h4-diag.sh'):
                self.run_dispatch(script)
            self.assertFalse((self.root / 'trace').exists())
            self.assertFalse((self.card / 'h4-diag.log').exists())
            self.assertEqual(list(self.ram.iterdir()), [])
            (upd / fname).unlink()

    def test_unified_firmware_allows_both_modes_and_diag_logs_dashcam_to_sd(self):
        (self.ram / 'hero4-fw-unified').write_text('1\n')
        (self.card / 'hero4-mode').write_text('dashcam\n')
        self.run_dispatch('h4-diag.sh')
        self.assertEqual((self.root / 'trace').read_text().splitlines(), ['dashcam'])
        self.assertTrue((self.card / 'h4-diag.log').exists())
        (self.card / 'h4-diag.log').unlink()
        (self.card / 'hero4-mode').write_text('webcam\n')
        self.run_dispatch('h4-diag.sh')
        self.assertFalse((self.card / 'h4-diag.log').exists())
        self.assertTrue((self.ram / 'hero4-diag.log').exists())
        self.assertIn(f'webcam log={self.ram}/hero4-diag.log', (self.root / 'trace').read_text())

    def test_armed_or_arming_4k_refuses_dashcam_and_sd_diag(self):
        for marker in ('hero4-4k-no-sd', 'hero4-4k-arming'):
            (self.ram / marker).write_text('1\n')
            (self.card / 'hero4-mode').write_text('dashcam\n')
            self.run_dispatch('h4.sh')
            self.run_dispatch('h4-diag.sh')
            self.assertFalse((self.root / 'trace').exists())
            self.assertFalse((self.card / 'h4-diag.log').exists())
            (self.ram / marker).unlink()
        (self.ram / 'hero4-4k-no-sd').write_text('1\n')
        (self.card / 'hero4-mode').write_text('webcam\n')
        self.run_dispatch()
        self.assertEqual((self.root / 'trace').read_text().splitlines(), ['webcam log='])

    def _run_webcam_scenario(self, script_path, *, unified=True, wait_rc=0, vbus_rc=0, prep_rc=0, ack_val='13387', insmod_rc=0, uvc_rc=0, loop_iters=1, bitrate_bytes=None):
        webcam_src = pathlib.Path(script_path).read_text()
        with tempfile.TemporaryDirectory() as td:
            base = pathlib.Path(td)
            card = base / 'card'; card.mkdir()
            ram = base / 'ram'; ram.mkdir()
            home = base / 'h4'; home.mkdir()
            bin_dir = base / 'bin'; bin_dir.mkdir()
            if unified:
                (ram / 'hero4-fw-unified').write_text('1\n')
            if bitrate_bytes is not None:
                (card / 'hero4-bitrate').write_bytes(bitrate_bytes)
            for tool in ('sleep', 'ifconfig', 'iptables', 'mknod', 'dmesg', 'head', 'ls', 'grep'):
                p = bin_dir / tool
                p.write_text('#!/bin/sh\nexit 0\n')
                p.chmod(0o755)
            (bin_dir / 'insmod').write_text(
                f'#!/bin/sh\necho "insmod $*" >> "{base}/trace"\n'
                f'case "$1" in *h4cam.ko) exit {insmod_rc} ;; esac\nexit 0\n'
            )
            (bin_dir / 'insmod').chmod(0o755)
            # Stub h4csi supporting ready, wait, set (75..81), and exact check-num
            (home / 'h4csi').write_text(
                '#!/bin/sh\n'
                f'echo "csi $*" >> "{base}/trace"\n'
                f'if [ "$1" = wait ]; then exit {wait_rc}; fi\n'
                f'if [ "$1" = ready ]; then exit {wait_rc}; fi\n'
                'if [ "$1" = set ] && [ "$2" = 0x43 ]; then\n'
                f'  case "$3" in 75|76|77|78|79|80|81) echo 1 > "{ram}/rtos_armed" ;; esac\n'
                '  exit 0\n'
                'fi\n'
                'if [ "$1" = check-num ] && [ "$2" = 0x4d ]; then\n'
                f'  if [ -f "{ram}/rtos_armed" ] && [ "{ack_val}" = "$3" ]; then echo "key 0x4d len 4 num {ack_val} expected $3 ok"; exit 0; fi\n'
                f'  echo "key 0x4d len 4 num 0 expected $3 mismatch"; exit 1\n'
                'fi\nexit 0\n'
            )
            (home / 'h4csi').chmod(0o755)
            (home / 'h4dash').write_text(
                '#!/bin/sh\n'
                f'echo "dash $*" >> "{base}/trace"\n'
                f'if [ "$1" = --has-vbus ]; then exit {vbus_rc}; fi\n'
                f'exit {prep_rc}\n'
            )
            (home / 'h4dash').chmod(0o755)
            (home / 'h4uvc').write_text(
                f'#!/bin/sh\necho "uvc $*" >> "{base}/trace"\nexit {uvc_rc}\n'
            )
            (home / 'h4uvc').chmod(0o755)
            (home / 'status.sh').write_text('#!/bin/sh\nexit 0\n')
            iters = ' '.join(str(i + 1) for i in range(loop_iters))
            script = (
                webcam_src
                .replace('/tmp/', str(ram) + '/')
                .replace('while true; do', f'for _once in {iters}; do')
            )
            (home / 'webcam.sh').write_text(script)
            env = {
                'PATH': f'{bin_dir}:/usr/bin:/bin',
                'H4HOME': str(home),
                'H4CARD': str(card),
                'H4CSI': str(home / 'h4csi'),
                'H4DIAG_LOG': str(ram / 'hero4-diag.log'),
            }
            proc = subprocess.run(['sh', str(home / 'webcam.sh')], env=env, capture_output=True, text=True)
            trace = (base / 'trace').read_text().splitlines() if (base / 'trace').exists() else []
            return proc.returncode, trace, (ram / 'hero4-4k-no-sd').exists(), (ram / 'hero4-4k-arming').exists()

    def test_webcam_handshake_strict_gates_both_scripts(self):
        for script_path in ('sdcard/h4/webcam.sh', 'sdcard-diag/h4/webcam.sh'):
            # Happy path: default 30 Mbps (CSI 0x43=78), prepares BEFORE arming, exact ACK succeeds.
            rc, trace, no_sd, arming = self._run_webcam_scenario(script_path)
            self.assertEqual(rc, 0, script_path)
            self.assertTrue(no_sd)
            self.assertFalse(arming)
            self.assertLess(trace.index('dash --prepare-webcam'), trace.index('csi set 0x43 78'))
            self.assertIn('uvc --4k -p', trace)

            # Selectable safe hero4-bitrate tiers (8/16/24/30 Mbps -> CSI 0x43=75..78);
            # invalid or over-ceiling (>38.4 Mbps H23) values fall back to default 30 Mbps (78).
            for raw, expected_code in (
                (b'8', '75'), (b'16\n', '76'), (b'24', '77'), (b'30\n', '78'),
                (b'16\r\n', '78'), (b'45\n', '78'), (b'60', '78'),
            ):
                rc, trace, no_sd, arming = self._run_webcam_scenario(script_path, bitrate_bytes=raw)
                self.assertEqual(rc, 0, f'{script_path} {raw!r}')
                self.assertIn(f'csi set 0x43 {expected_code}', trace, f'{script_path} {raw!r}')

            # Prefix mismatch (133870 != 13387): refuses 4K and leaves arming marker set!
            rc, trace, no_sd, arming = self._run_webcam_scenario(script_path, ack_val='133870')
            self.assertEqual(rc, 1)
            self.assertFalse(no_sd)
            self.assertTrue(arming)
            self.assertFalse(any(line.startswith('uvc ') for line in trace))

            # Missing unified marker: refuses immediately with zero CSI/UVC calls.
            rc, trace, no_sd, arming = self._run_webcam_scenario(script_path, unified=False)
            self.assertEqual(rc, 1)
            self.assertEqual(trace, [])
            self.assertFalse(no_sd)
            self.assertFalse(arming)

            # wait 30 timeout: refuses before prepare/arming.
            rc, trace, no_sd, arming = self._run_webcam_scenario(script_path, wait_rc=1)
            self.assertEqual(rc, 1)
            self.assertEqual(trace, ['csi wait 30'])
            self.assertFalse(arming)

            # prepare-webcam failure (e.g., overheating): refuses BEFORE arming CSI 0x43=75..78.
            rc, trace, no_sd, arming = self._run_webcam_scenario(script_path, prep_rc=1)
            self.assertEqual(rc, 1)
            self.assertFalse(arming)
            self.assertNotIn('csi set 0x43 78', trace)
            self.assertNotIn('csi set 0x43 75', trace)
            self.assertFalse(any(line.startswith('uvc ') for line in trace))

            # h4cam.ko insmod failure (and /sys/module/h4cam absent on host): refuses to start h4uvc.
            rc, trace, no_sd, arming = self._run_webcam_scenario(script_path, insmod_rc=1)
            self.assertEqual(rc, 1)
            self.assertTrue(no_sd)
            self.assertFalse(any(line.startswith('uvc ') for line in trace))

            # Battery-only boot (no USB VBUS): exits 0 cleanly without arming 4K or touching camera modes.
            rc, trace, no_sd, arming = self._run_webcam_scenario(script_path, vbus_rc=1)
            self.assertEqual(rc, 0, script_path)
            self.assertEqual(trace, ['csi wait 30', 'dash --has-vbus'])
            self.assertFalse(no_sd)
            self.assertFalse(arming)

            # USB unplug auto-poweroff (h4uvc rc=42): exits loop immediately without respawning h4uvc.
            rc, trace, no_sd, arming = self._run_webcam_scenario(script_path, uvc_rc=42, loop_iters=3)
            self.assertEqual(rc, 0, script_path)
            self.assertEqual(trace.count('uvc --4k -p'), 1)

    def test_make_test_bundle_rejects_unverified_or_non_unified_firmware(self):
        import sys
        sys.path.insert(0, str(pathlib.Path('scripts').resolve()))
        import make_test_bundle
        with tempfile.TemporaryDirectory() as td:
            upd = pathlib.Path(td) / 'UPDATE'
            upd.mkdir()
            for name in make_test_bundle.FIRMWARE_MEMBERS:
                (upd / name).write_bytes(b'dummy')
            # Missing patch-manifest.json must fail.
            with self.assertRaises(SystemExit):
                make_test_bundle.verify_firmware(upd)
            # Non-unified or unsafe mode must fail.
            members = {n: make_test_bundle.digest(upd / n) for n in make_test_bundle.FIRMWARE_MEMBERS}
            (pathlib.Path(td) / 'patch-manifest.json').write_text(
                '{"firmware_mode":"usb-wake-only","tf_card_update_safe":true,"members":'
                + __import__('json').dumps(members) + '}'
            )
            with self.assertRaises(SystemExit):
                make_test_bundle.verify_firmware(upd)
            # Extra AppleDouble file inside UPDATE must fail.
            (pathlib.Path(td) / 'patch-manifest.json').write_text(
                '{"firmware_mode":"unified-tf-safe-dual-mode","tf_card_update_safe":true,"members":'
                + __import__('json').dumps(members) + '}'
            )
            (upd / '._hd4_update.txt').write_bytes(b'junk')
            with self.assertRaises(SystemExit):
                make_test_bundle.verify_firmware(upd)
            (upd / '._hd4_update.txt').unlink()
            # Valid unified manifest succeeds.
            info = make_test_bundle.verify_firmware(upd)
            self.assertTrue(info['verified_against_manifest'])
            self.assertEqual(info['firmware_mode'], 'unified-tf-safe-dual-mode')
            self.assertTrue(info['tf_card_update_safe'])

    def test_h4cam_uvc11_processing_unit_descriptor(self):
        # Windows 11 usbvideo.sys rejects bLength < 10 + bControlSize when bcdUVC >= 0x0110
        # with Event ID 228 / Code 10 (0xC01F0000). Guard both source and compiled h4cam.ko.
        src = pathlib.Path('src/h4cam/h4cam.c').read_text()
        self.assertIn('struct uvc_processing_unit_uvc11', src)
        self.assertIn('bmVideoStandards', src)
        ko = pathlib.Path('build/modules/h4cam.ko')
        if ko.exists():
            blob = ko.read_bytes()
            uvc11_pu = bytes([12, 0x24, 0x05, 2, 1, 0, 0, 2, 0, 0, 0, 0])
            uvc10_pu = bytes([11, 0x24, 0x05, 2, 1, 0, 0, 2, 0, 0, 0])
            self.assertIn(uvc11_pu, blob)
            self.assertNotIn(uvc10_pu, blob)

    def test_windows_bulk_reopen_guards_present(self):
        # Guard against Windows bulk UVC close/reopen ep85 NAK wedge and
        # Selective Suspend -ESHUTDOWN halt latch.
        udc = pathlib.Path('src/ambarella_udc/ambarella_udc.c').read_text()
        self.assertIn('USB_EP_POLL_DEMAND', udc)
        self.assertIn('stuck_nak = !ep->dma_going', udc)
        self.assertIn('ep->halted = 0;', udc)
        uvc_vid = pathlib.Path('src/h4cam/uvc_video.c').read_text()
        self.assertGreaterEqual(uvc_vid.count('if (ret != -ESHUTDOWN)'), 2)


if __name__ == '__main__':
    unittest.main()
