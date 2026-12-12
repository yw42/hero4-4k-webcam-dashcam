# SPDX-License-Identifier: GPL-2.0
"""Exact shipped members, independent of ZIP compression or metadata."""
import hashlib
import zipfile

MEMBERS = {
    'camera_firmware.bin': (67196744, 'f1be2cce699691cd1cd7754cad51b82fdb0c99c036a913bc11024454ec5e29c1'),
    'camera_loaders.bin': (1198156, 'd98d52b11e3730a66be64880ebc9207a04ad23f2f139e4db307b263225bc6566'),
    'hd4_update.txt': (49, '8954f40fd968a0bde7956061760ad561222b42fb76dca986e928c529f4c5cb85'),
}

def read_update(path):
    with zipfile.ZipFile(path) as z:
        if sorted(z.namelist()) != sorted(MEMBERS):
            raise ValueError('update must contain exactly the three expected members, without duplicates')
        files = {}
        for name, (size, digest) in MEMBERS.items():
            info = z.getinfo(name)
            if info.file_size != size or info.flag_bits & 1:
                raise ValueError(f'{name}: unexpected size or encrypted member')
            data = z.read(name)
            if hashlib.sha256(data).hexdigest() != digest:
                raise ValueError(f'{name}: not the supported stock v05.00.00 bytes')
            files[name] = data
        return files
