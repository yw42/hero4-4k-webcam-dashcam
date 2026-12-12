#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Read the camera's own log over the USB Ethernet link.

Webcam mode has no shell, and the strict 4K firmware must not write to the SD
card, so the log lives in RAM and h4uvc serves it over the CDC ECM interface
that the gadget also exposes. Nothing is written anywhere on either side.

    python3 scripts/fetch_camera_log_macos.py --all

The camera answers on 169.254.77.1:2324 with:

    /diag   /tmp/hero4-diag.log     the diagnostic h4.sh/webcam.sh/status.sh log
    /log    /tmp/hero4-webcam.log   h4uvc's own output in release mode
    /udc    /proc/ambarella/udc     UDC state, for a quick sanity check

If the Mac has no address on the camera's link, macOS usually self-assigns
169.254.x.x; otherwise:

    sudo ifconfig enX 169.254.77.2 netmask 255.255.0.0
"""
import argparse
import pathlib
import socket
import sys

HOST, PORT = '169.254.77.1', 2324
TARGETS = {'/diag': 'camera-diag.log', '/log': 'camera-h4uvc.log', '/udc': 'camera-udc.txt'}


def http_get(host, port, path, timeout=6.0):
    conn = socket.create_connection((host, port), timeout=timeout)
    try:
        conn.sendall(('GET %s HTTP/1.0\r\nHost: %s\r\n\r\n' % (path, host)).encode())
        chunks = []
        while True:
            data = conn.recv(65536)
            if not data:
                break
            chunks.append(data)
    finally:
        conn.close()
    raw = b''.join(chunks)
    head, sep, body = raw.partition(b'\r\n\r\n')
    if not sep:
        return raw, None
    return body, head.split(b'\r\n', 1)[0].decode('latin-1', 'replace')


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--host', default=HOST)
    ap.add_argument('--port', type=int, default=PORT)
    ap.add_argument('--all', action='store_true', help='fetch /diag, /log and /udc')
    ap.add_argument('--path', default='/diag', choices=sorted(TARGETS),
                    help='single path to fetch when --all is not given')
    ap.add_argument('--out', default=None,
                    help='file (single) or directory (--all); default build/logs/')
    args = ap.parse_args()

    targets = TARGETS if args.all else {args.path: TARGETS[args.path]}
    out = pathlib.Path(args.out or 'build/logs')

    failed = 0
    for path, name in targets.items():
        try:
            body, status = http_get(args.host, args.port, path)
        except OSError as exc:
            print('%-6s unreachable: %s' % (path, exc))
            failed += 1
            continue
        dest = out / name if args.all or out.is_dir() else out
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_bytes(body)
        print('%-6s %-20s %8d bytes  %s' % (path, status or 'no status', len(body), dest))
        if status and '200' not in status:
            failed += 1

    if failed:
        print('\nSome requests failed. Check that the camera is plugged in and that the Mac has'
              '\nan address on its link (ifconfig | grep 169.254).', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
