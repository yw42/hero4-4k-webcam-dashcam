#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Build the package that goes to whoever runs the camera on real hardware.

    python3 scripts/make_test_bundle.py build/bundle-YYYYMMDD [--firmware DIR]

Layout of the result:

    README-FIRST.md        docs/REMOTE_TEST_RUNBOOK.md, written for the operator
    SHA256SUMS.txt         `sha256sum -c` / `shasum -a 256 -c` compatible
    bundle-manifest.json   what each part is and where it came from
    firmware/UPDATE/       patched firmware, only needed if the camera is not flashed
    card/                  release card: no SD writes, for acceptance runs
    card-diag/             diagnostic card: dashcam writes h4-diag.log; 4K webcam logs to /tmp (:2324/diag)
    examples/              hero4-mode samples
    host/                  host-side evidence collector

Both cards are rebuilt from sdcard/, sdcard-diag/ and the verified build outputs,
so a bundle cannot silently ship a stale card. Archives (`<dst>.tar.gz`, plus `.zip`
when available) are written next to the directory. Run from the repository root.
"""
import argparse
import hashlib
import json
import pathlib
import shutil
import subprocess
import sys
import tarfile

from assemble_card import assemble
from make_diag_card import build as build_diag_card

DEFAULT_FIRMWARE = pathlib.Path('build/firmware-unified-20261212/UPDATE')
FIRMWARE_MEMBERS = ('camera_firmware.bin', 'camera_loaders.bin', 'hd4_update.txt')


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def verify_firmware(src):
    """Require unified TF-safe patch-manifest.json and exact 3/3 UPDATE members."""
    if not src.is_dir():
        raise SystemExit(f'firmware directory not found: {src}')
    present = sorted(p.name for p in src.iterdir())
    if present != sorted(FIRMWARE_MEMBERS):
        raise SystemExit(f'firmware UPDATE directory must contain exact members {list(FIRMWARE_MEMBERS)}, got {present}')
    manifest_path = src.parent / 'patch-manifest.json'
    if not manifest_path.is_file():
        raise SystemExit(f'refusing to bundle unverified firmware: missing {manifest_path}')
    manifest = json.loads(manifest_path.read_text())
    if manifest.get('firmware_mode') != 'unified-tf-safe-dual-mode' or manifest.get('tf_card_update_safe') is not True:
        raise SystemExit(
            f'refusing to bundle non-unified/unsafe firmware: '
            f'firmware_mode={manifest.get("firmware_mode")!r}, tf_card_update_safe={manifest.get("tf_card_update_safe")!r}'
        )
    members = manifest.get('members') or {}
    if sorted(members.keys()) != sorted(FIRMWARE_MEMBERS):
        raise SystemExit(f'patch-manifest.json members mismatch: {sorted(members.keys())}')
    for name in FIRMWARE_MEMBERS:
        got, want = digest(src / name), members[name]
        if got != want:
            raise SystemExit(f'firmware member does not match the manifest: {name}')
    return {
        'verified_against_manifest': True,
        'firmware_mode': manifest['firmware_mode'],
        'tf_card_update_safe': manifest['tf_card_update_safe'],
        'hardware_validation': manifest.get('hardware_validation'),
        'manifest_path': manifest_path,
        'members': {n: members[n] for n in FIRMWARE_MEMBERS},
    }


def write_checksums(root):
    lines = []
    for path in sorted(root.rglob('*')):
        if not path.is_file():
            continue
        rel = path.relative_to(root)
        if rel.as_posix() in ('SHA256SUMS.txt', 'bundle-manifest.json'):
            continue
        lines.append(f'{digest(path)}  {rel.as_posix()}')
    (root / 'SHA256SUMS.txt').write_text('\n'.join(lines) + '\n')
    return len(lines)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('dst', help='bundled directory; must not exist yet')
    ap.add_argument('--firmware', default=str(DEFAULT_FIRMWARE),
                    help=f'directory holding the three UPDATE members (default: {DEFAULT_FIRMWARE})')
    args = ap.parse_args()

    dst = pathlib.Path(args.dst)
    firmware = pathlib.Path(args.firmware)
    if dst.exists():
        raise SystemExit(f'destination exists: {dst}')

    firmware_info = verify_firmware(firmware)

    dst.mkdir(parents=True)
    shutil.copytree(firmware, dst / 'firmware' / 'UPDATE')
    shutil.copy2(firmware_info.pop('manifest_path'), dst / 'firmware' / 'patch-manifest.json')
    card = assemble(dst / 'card')
    diag = build_diag_card(dst / 'card-diag')
    shutil.copytree('examples', dst / 'examples')
    (dst / 'host').mkdir()
    collectors = sorted(pathlib.Path('scripts').glob('collect_uvc_*'))
    if not collectors:
        raise SystemExit('no host collectors found under scripts/')
    for path in collectors:
        shutil.copy2(path, dst / 'host' / path.name)
    shutil.copy2('docs/REMOTE_TEST_RUNBOOK.md', dst / 'README-FIRST.md')

    (dst / 'bundle-manifest.json').write_text(json.dumps({
        'purpose': 'HERO4 unified TF-safe dual-mode hardware test package: firmware, both cards, operator runbook, host collector',
        'release_card_scripts': {rel: digest(pathlib.Path('sdcard') / rel)
                                 for rel in ('h4.sh', 'h4/webcam.sh')},
        'diagnostic_card_scripts': {rel: digest(pathlib.Path('sdcard-diag') / rel)
                                    for rel in ('h4.sh', 'h4/webcam.sh')},
        'firmware': firmware_info,
        'notes': [
            'firmware/UPDATE/ is the unified TF-safe dual-mode firmware (boot default is stock SD read/write; 4K no-SD-write mode is runtime-armed in webcam mode via CSI 0x43=75 -> ACK 0x4d=13387).',
            'card/ is the release card; never writes diagnostic logs to the SD card.',
            'card-diag/ writes h4-diag.log to the card in dashcam mode, and strictly logs to /tmp/hero4-diag.log (served on 169.254.77.1:2324/diag, zero SD writes) in unified 4K webcam mode.',
            'Hardware validation of the unified firmware, dashcam, and runtime-armed 4K paths is NOT_RUN.',
        ],
    }, indent=2) + '\n')
    count = write_checksums(dst)

    archives = []
    tar_path = dst.parent / (dst.name + '.tar.gz')
    with tarfile.open(tar_path, 'w:gz') as tar:
        tar.add(dst, arcname=dst.name)
    archives.append(tar_path)
    if shutil.which('zip'):
        zip_path = (dst.parent / (dst.name + '.zip')).resolve()
        subprocess.run(['zip', '-qr', '-X', str(zip_path), dst.name],
                       cwd=str(dst.parent.resolve()), check=True)
        archives.append(zip_path)

    print(f'{dst}  ({count} files, checksums written)')
    print(f'firmware manifest verified: {firmware_info["verified_against_manifest"]}')
    for a in archives:
        print(f'archive: {a}  ({a.stat().st_size} bytes)')
    print('send README-FIRST.md with the archives; the operator starts there')


if __name__ == '__main__':
    sys.exit(main())
