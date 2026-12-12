#!/usr/bin/env python3
"""Open/close the HERO4 command-mode USB device; no reset or loader writes."""
import datetime
import os
from pathlib import Path
import sys


def main():
    log = Path(__file__).resolve().parents[1] / 'build' / 'logs' / (
        'usb-open-probe-' + datetime.datetime.now(datetime.timezone.utc).strftime('%Y%m%dT%H%M%S%fZ') + '.log'
    )
    print('Log:', log, flush=True)
    with log.open('xb') as output:
        os.dup2(output.fileno(), 1)
        os.dup2(output.fileno(), 2)
        os.environ['LIBUSB_DEBUG'] = '4'
        import libusb_package
        import usb.backend.libusb1
        import usb.core
        backend = usb.backend.libusb1.get_backend(find_library=libusb_package.find_library)
        print('Effective UID:', os.geteuid(), flush=True)
        device = usb.core.find(idVendor=0x4255, idProduct=0x0009, backend=backend)
        if device is None:
            print('DEVICE_ABSENT', flush=True)
            return 2
        print('DEVICE_FOUND; opening only, no reset/configuration/write', flush=True)
        try:
            device._ctx.managed_open()
            print('OPEN_HANDLE_OK (does not prove exclusive access)', flush=True)
            descriptor = bytes(device.ctrl_transfer(0x80, 6, 0x0100, 0, 18, timeout=3000))
            print('DEVICE_DESCRIPTOR:', descriptor.hex(), flush=True)
            if len(descriptor) != 18 or descriptor[8:12] != bytes.fromhex('55420900'):
                print('DESCRIPTOR_MISMATCH', flush=True)
                return 3
            print('CONTROL_READ_OK', flush=True)
            device._ctx.managed_close()
            print('CLOSED', flush=True)
            return 0
        except usb.core.USBError as error:
            print('OPEN_FAILED:', repr(error), flush=True)
            return 1


if __name__ == '__main__':
    sys.exit(main())
