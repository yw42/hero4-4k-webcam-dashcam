#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Host fixture tests; do not emulate NAND hardware or prove kernel safety."""
import hashlib
import json
import pathlib
import socket
import subprocess
import sys
import tempfile
import time
import unittest
import urllib.error
import urllib.request

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'scripts'))
from pack_usb_backup_initrd import encode, parse


class BackupTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(prefix='h4-backup-test-')
        cls.work = pathlib.Path(cls.tmp.name)
        cls.fixture = bytes(range(256)) * (8 * 1024 * 1024 // 256)
        cls.path = cls.work / 'nand.fixture'
        cls.path.write_bytes(cls.fixture)
        cls.proc = subprocess.Popen([str(ROOT / 'build/usb-backup-bootstrap/backup-server-host-test'),
                                     str(cls.path)], stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        cls.opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
        for _ in range(50):
            try:
                cls.opener.open('http://127.0.0.1:2324/info', timeout=1).close()
                break
            except OSError:
                if cls.proc.poll() is not None:
                    raise RuntimeError(cls.proc.stderr.read().decode())
                time.sleep(0.1)
        else:
            raise RuntimeError('test server did not start')

    @classmethod
    def tearDownClass(cls):
        cls.proc.terminate()
        cls.proc.communicate(timeout=5)
        cls.tmp.cleanup()

    def get(self, path):
        with self.opener.open('http://127.0.0.1:2324' + path, timeout=10) as r:
            data = r.read()
            self.assertEqual(len(data), int(r.headers['Content-Length']))
            return data

    def test_data_raw_and_geometry(self):
        info = json.loads(self.get('/info'))
        self.assertTrue(info['read_only'])
        self.assertEqual(info['size'], len(self.fixture))
        self.assertEqual(self.get('/data/1'), self.fixture[4 * 1024 * 1024:])
        raw = self.get('/raw/0')
        self.assertEqual(len(raw), 4 * 1024 * 1024 // 2048 * 2112)
        for off in range(0, len(raw), 2112):
            self.assertEqual(raw[off:off + 2048], bytes(range(256)) * 8)
            self.assertEqual(raw[off + 2048:off + 2112], b'\xff' * 64)

    def test_reject_write_and_arbitrary_paths(self):
        for path in ['/data/-1', '/data/9999', '/data/0?x', '/data/0/../../etc/passwd',
                     '/raw/0;reboot', '/etc/passwd', '/recover']:
            with self.assertRaises(urllib.error.HTTPError):
                self.get(path)
        with socket.create_connection(('127.0.0.1', 2324), timeout=2) as s:
            s.sendall(b'POST /data/0 HTTP/1.0\r\nContent-Length: 0\r\n\r\n')
            self.assertIn(b'400', s.recv(512))
        self.assertEqual(hashlib.sha256(self.path.read_bytes()).digest(),
                         hashlib.sha256(self.fixture).digest())

    def test_host_backup_verification(self):
        out = self.work / 'received'
        subprocess.run([sys.executable, str(ROOT / 'scripts/fetch_nand_backup.py'), str(out),
                        '--url', 'http://127.0.0.1:2324'], check=True, stdout=subprocess.DEVNULL)
        manifest = json.loads((out / 'backup-manifest.json').read_text())
        self.assertTrue(manifest['status'].startswith('complete'))
        self.assertEqual(len(manifest['chunks']), 4)
        self.assertEqual((out / 'data-000.bin').read_bytes() + (out / 'data-001.bin').read_bytes(), self.fixture)

    def test_cpio_roundtrip_and_reject_traversal(self):
        fields = [0, 0o100755, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0]
        data = encode([('init', fields, b'hello'), ('TRAILER!!!', [0] * 13, b'')])
        self.assertEqual(list(parse(data))[0][2], b'hello')
        with self.assertRaises(ValueError):
            list(parse(encode([('../escape', fields, b'x'), ('TRAILER!!!', [0] * 13, b'')])))


if __name__ == '__main__':
    unittest.main()
