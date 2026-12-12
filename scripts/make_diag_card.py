#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Assemble the diagnostic variant of a test card.

Same layout and the same binaries as scripts/assemble_card.py, except that
h4.sh and h4/webcam.sh are taken from sdcard-diag/ instead of sdcard/. Those two
scripts keep the release behaviour and additionally append their progress to
h4-diag.log in the card root. That log is the only channel that survives power
loss on the camera side: the camera keeps its own logs in /tmp (lost on power
off) and the runtime image opens no shell. See docs/HARDWARE_DEBUG.md.

Run from the repository root, like assemble_card.py:

    python3 scripts/make_diag_card.py build/card-diag-new

The destination must not exist. The diagnostic build writes to the SD card, so
use it only on the webcam/dashcam bring-up path, never on the 4K no-SD-write
candidate.
"""
import hashlib
import json
import pathlib
import shutil
import sys

from assemble_card import assemble

SCRIPTS = ('h4.sh', 'h4/webcam.sh')


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def build(dst):
    """Assemble a diagnostic card at dst (must not exist) and return it."""
    dst = pathlib.Path(dst)
    assemble(dst)
    shutil.copy2('sdcard-diag/h4.sh', dst / 'h4.sh')
    # Copy the whole diagnostic h4/ over the release one, so files that only the
    # diagnostic card needs (status.sh) reach the card without a second list.
    for extra in sorted(pathlib.Path('sdcard-diag/h4').iterdir()):
        if extra.is_file():
            shutil.copy2(extra, dst / 'h4' / extra.name)
    release = {rel: digest(pathlib.Path('sdcard') / rel) for rel in SCRIPTS}
    changed = [rel for rel in SCRIPTS if digest(dst / rel) != release[rel]]
    if changed != list(SCRIPTS):
        raise SystemExit(f'diagnostic scripts did not replace the release ones: {changed}')
    artifacts = {str(p.relative_to(dst)): digest(p)
                 for p in sorted(dst.rglob('*')) if p.is_file()}
    (dst / 'h4-diag-manifest.json').write_text(json.dumps({
        'purpose': ('diagnostic build: release layout, binaries and mode dispatch, with h4.sh and '
                    'h4/webcam.sh replaced by the instrumented versions in sdcard-diag/'),
        'log': ('dashcam: h4-diag.log in card root (survives power loss); '
                'unified 4K webcam: /tmp/hero4-diag.log in RAM only (served on 169.254.77.1:2324/diag, zero SD writes)'),
        'writes_sd_card': 'dashcam_only_never_in_4k_webcam',
        'release_scripts': release,
        'note': ('Debugging only, on already-flashed firmware. Restore the release scripts from '
                 'sdcard/ afterwards and delete h4-diag.log.'),
        'artifacts': artifacts,
    }, indent=2) + '\n')
    return dst


def main(dst=None):
    print(build(dst if dst is not None else sys.argv[1]))


if __name__ == '__main__':
    main()
