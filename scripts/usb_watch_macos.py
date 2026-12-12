#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Timestamped USB attach/detach timeline on macOS.

The camera-side log says what the camera did; this says what the host saw, and
when. Both are needed to tell "the gadget was never configured" from "it was
configured and then disappeared".

    python3 scripts/usb_watch_macos.py [-i interval] [-o outfile]

Prints a line whenever the set of USB devices changes, and marks the two
identities this project cares about:

    2672:000e   stock GoPro (StillImage/PTP) - the custom service did not take over
    1d6b:0104   our UVC gadget - the host is talking to h4cam

Runs until interrupted. Only reads ioreg, never touches the device.
"""
import argparse
import datetime
import re
import subprocess
import sys
import time

INTERESTING = {
    ('2672', '000e'): 'stock GoPro (PTP) -> custom service is NOT running',
    ('1d6b', '0104'): 'our UVC gadget -> h4cam is on the bus',
}

FIELD = re.compile(r'"(USB Product Name|idVendor|idProduct)" = (?:")?([^"\n]+)')


def snapshot():
    """Map of 'name vid:pid' for every USB device currently attached."""
    try:
        out = subprocess.run(['ioreg', '-p', 'IOUSB', '-l', '-w', '0'],
                             capture_output=True, text=True, timeout=10).stdout
    except Exception:
        return set()
    devices, name, vid, pid = set(), None, None, None
    for line in out.splitlines():
        m = FIELD.search(line)
        if not m:
            continue
        key, value = m.group(1), m.group(2).strip()
        if key == 'USB Product Name':
            name = value
        elif key == 'idVendor':
            vid = int(value)
        elif key == 'idProduct':
            pid = int(value)
            if name is not None and vid is not None:
                devices.add('%s %04x:%04x' % (name, vid, pid))
            name = vid = pid = None
    return devices


def describe(entry):
    _, ids = entry.rsplit(' ', 1)
    return INTERESTING.get(tuple(ids.split(':')), '')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('-i', '--interval', type=float, default=0.4)
    ap.add_argument('-o', '--output', default=None)
    args = ap.parse_args()

    log = open(args.output, 'a', buffering=1) if args.output else None

    def emit(msg):
        stamp = datetime.datetime.now().strftime('%H:%M:%S.%f')[:-3]
        line = '%s %s' % (stamp, msg)
        print(line, flush=True)
        if log:
            log.write(line + '\n')

    before = snapshot()
    emit('start, %d USB device(s)%s' % (
        len(before), ''.join('\n           ' + d + ('  <- ' + describe(d) if describe(d) else '') for d in sorted(before))))
    try:
        while True:
            time.sleep(args.interval)
            now = snapshot()
            if now == before:
                continue
            for gone in sorted(before - now):
                emit('REMOVED  ' + gone + ('  <- ' + describe(gone) if describe(gone) else ''))
            for new in sorted(now - before):
                emit('ADDED    ' + new + ('  <- ' + describe(new) if describe(new) else ''))
            before = now
    except KeyboardInterrupt:
        emit('stopped')


if __name__ == '__main__':
    sys.exit(main())
