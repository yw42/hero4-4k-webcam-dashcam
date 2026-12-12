#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Assemble an offline test card directory. No active mode selected by default."""
import hashlib
import json
import pathlib
import shutil
import sys
import tempfile
import os

MODULES=('usb-common','udc-core','ambarella_udc_h4','libcomposite','h4_udc_dev','videodev','h4cam')

def assemble(dst):
    if dst.exists(): raise ValueError('destination exists; choose a fresh directory')
    report=json.loads(pathlib.Path('build/module-check.json').read_text())
    if report['missing_symbols'] or report['wrong_vermagic'] or report['unresolved_user_symbols']:
        raise ValueError('build verification failed')
    required=[pathlib.Path('build/modules')/(m+'.ko') for m in MODULES]
    required += [pathlib.Path('build/tools')/t for t in ('h4csi','h4dash','h4uvc')]
    for p in required:
        if report['artifacts'].get(str(p))!=hashlib.sha256(p.read_bytes()).hexdigest():
            raise ValueError(f'build changed since verification: {p}')
    dst.parent.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(dir=dst.parent) as tmp:
        stage=pathlib.Path(tmp)/'card';shutil.copytree('sdcard',stage)
        for p in required: shutil.copy2(p,stage/'h4'/p.name)
        (stage/'README-TEST.txt').write_text(
            'OFFLINE TEST BUILD (Unified TF-Safe Dual-Mode Runtime).\n'
            'Requires the separate unified patched firmware (scripts/patch_firmware.py) for USB1 auto-wake and runtime-armed 4K no-SD-write webcam mode.\n'
            'Boot default preserves stock SD writes so TF-card UPDATE/ flashing and hero4-mode=dashcam work normally.\n'
            'In hero4-mode=webcam, webcam.sh arms RTOS 4K no-SD-write mode via CSI 0x43=75 and verifies CSI 0x4d=13387 before starting h4uvc --4k.\n'
            'No UPDATE folder is included; never flash automatically.\n'
            'Copy an examples/hero4-mode.* file to hero4-mode only after reading docs/HARDWARE_TESTS.md.\n'
        )
        artifacts={str(p.relative_to(stage)):hashlib.sha256(p.read_bytes()).hexdigest() for p in stage.rglob('*') if p.is_file()}
        (stage/'card-manifest.json').write_text(json.dumps({
            'hardware':'NOT_RUN',
            'firmware_mode':'REQUIRES_UNIFIED_TF_SAFE_FIRMWARE',
            'usb_auto_wake':'REQUIRES_UNIFIED_TF_SAFE_FIRMWARE',
            'usb_4k':'RUNTIME_ARMED_CSI_0x43_75_ACK_0x4d_13387_HARDWARE_NOT_RUN',
            'artifacts':artifacts,
        },indent=2)+'\n')
        os.rename(stage,dst)
    print(dst)

if __name__=='__main__': assemble(pathlib.Path(sys.argv[1]))
