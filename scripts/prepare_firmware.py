#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Verify stock UPDATE.zip and materialize an analysis copy, never execute it."""
import gzip
import hashlib
import json
import pathlib
import subprocess
import sys
from fwunpack import sections
from update_package import read_update

OUT = pathlib.Path(__file__).resolve().parent.parent / 'firmware' / 'v05.00.00'

def main():
    path = pathlib.Path(sys.argv[1])
    files = read_update(path)
    fw = files['camera_firmware.bin']
    parts = sections(fw)
    if len(parts) != 5:
        raise ValueError('expected five firmware sections')
    OUT.mkdir(parents=True, exist_ok=False)
    for name, data in files.items():
        (OUT / name).write_bytes(data)
    secdir = OUT / 'sections'; secdir.mkdir()
    manifest = {'zip_sha256': hashlib.sha256(path.read_bytes()).hexdigest(),
                'members': {n: hashlib.sha256(d).hexdigest() for n,d in files.items()}, 'sections': []}
    for i,s in enumerate(parts):
        data = fw[s['start']:s['start']+s['length']]
        (secdir / f'section_{i}').write_bytes(data)
        manifest['sections'].append(dict(index=i, **s, sha256=hashlib.sha256(data).hexdigest()))
    kernel = (secdir / 'section_3').read_bytes()
    a,b = kernel.index(b'IKCFG_ST'), kernel.index(b'IKCFG_ED')
    (OUT / 'kernel.config').write_bytes(gzip.decompress(kernel[a+8:b]))
    (OUT / 'manifest.json').write_text(json.dumps(manifest, indent=2)+'\n')
    subprocess.run([str(pathlib.Path(sys.executable).parent / 'ubireader_extract_files'), '-o', str(OUT/'rootfs-safe'), str(secdir/'section_4')], check=True)
    print(OUT)

if __name__ == '__main__':
    main()
