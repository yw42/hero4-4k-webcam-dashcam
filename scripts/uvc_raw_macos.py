#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Raw UVC session on macOS, bypassing AVFoundation.

AVFoundation does not expose the frame-based H.264 format this gadget
advertises, so it never even sends SET_CUR(PROBE) and the camera never streams.
The USB stack itself is fine: the device enumerates as a UVC camera. This tool
therefore opens the device through libusb, reads the descriptors as the host
sees them, and drives the UVC state machine by hand:

    SET_CUR(PROBE) -> GET_CUR(PROBE) -> SET_CUR(COMMIT) -> SET_INTERFACE(alt=1)
    -> bulk IN -> UVC payload headers -> Annex-B H.264

That is the same sequence any UVC host performs, so a successful run proves the
device's streaming path end to end and yields the original H.264 bitstream for
analysis.

    python3 scripts/uvc_raw_macos.py info
    python3 scripts/uvc_raw_macos.py stream --seconds 10 --out build/capture/uvc.h264

Needs pyusb and libusb-package (already installed in .venv):

    .venv/bin/pip install pyusb libusb-package
    .venv/bin/python scripts/uvc_raw_macos.py info

The capture writer keeps the payload as Annex-B: the gadget sends the encoder's
elementary stream unchanged, one access unit per frame, with a 2-byte UVC
payload header in front of each packet.
"""
import argparse
import os
import struct
import sys
import time

import usb.core
import usb.util
import usb.backend.libusb1

try:
    import libusb_package
    BACKEND = usb.backend.libusb1.get_backend(find_library=libusb_package.find_library)
except ImportError:                                   # system libusb instead
    BACKEND = usb.backend.libusb1.get_backend()

VENDOR, PRODUCT = 0x1d6b, 0x0104

CC_VIDEO = 0x0e
SC_VIDEOCONTROL = 0x01
SC_VIDEOSTREAMING = 0x02

CS_INTERFACE = 0x24
VS_INPUT_HEADER = 0x01
VS_FORMAT_UNCOMPRESSED = 0x04
VS_FORMAT_MJPEG = 0x06
VS_FORMAT_FRAME_BASED = 0x10
VS_FRAME_UNCOMPRESSED = 0x05
VS_FRAME_MJPEG = 0x07
VS_FRAME_FRAME_BASED = 0x11
VS_COLOR_MATCHING = 0x0d

FORMAT_NAMES = {
    VS_FORMAT_UNCOMPRESSED: 'uncompressed',
    VS_FORMAT_MJPEG: 'MJPEG',
    VS_FORMAT_FRAME_BASED: 'frame-based (H.264)',
}

# UVC streaming control, 34 bytes: bmHint, bFormatIndex, bFrameIndex,
# dwFrameInterval, wKeyFrameRate, wPFrameRate, wCompQuality, wCompWindowSize,
# wDelay, dwMaxVideoFrameSize, dwMaxPayloadTransferSize, dwClockFrequency,
# bmFramingInfo, bPreferedVersion, bMinVersion, bMaxVersion.
PROBE = struct.Struct('<HBBIHHHHHIIIBBBB')


def find():
    dev = usb.core.find(idVendor=VENDOR, idProduct=PRODUCT, backend=BACKEND)
    if dev is None:
        raise SystemExit('device %04x:%04x not found - is the camera booted and plugged in?'
                         % (VENDOR, PRODUCT))
    return dev


def raw_config_descriptor(dev):
    """The whole configuration descriptor, class-specific entries included.

    pyusb only parses standard descriptors, and the UVC format lives in the
    class-specific ones, so the raw bytes are fetched and walked here.
    """
    cfg = dev.ctrl_transfer(0x80, 0x06, 0x0200, 0, 0x2000)
    return bytes(cfg)


def parse_descriptors(raw):
    """Walk a configuration descriptor into interfaces, endpoints and UVC bits."""
    out = {'interfaces': [], 'vs': None, 'vc': None, 'formats': [], 'frames': []}
    i = 0
    intf = None
    while i + 2 <= len(raw):
        blen, btype = raw[i], raw[i + 1]
        if blen < 2 or i + blen > len(raw):
            break
        body = raw[i:i + blen]
        if btype == 4 and blen >= 9:                      # interface
            iface, alt, neps, cls, sub, proto = struct.unpack('<BBBBBB', body[2:8])
            intf = {'number': iface, 'alt': alt, 'endpoints': 0, 'class': cls,
                    'subclass': sub, 'protocol': proto, 'ep_list': []}
            out['interfaces'].append(intf)
            if cls == CC_VIDEO and sub == SC_VIDEOSTREAMING and out['vs'] is None:
                out['vs'] = intf
            if cls == CC_VIDEO and sub == SC_VIDEOCONTROL and out['vc'] is None:
                out['vc'] = intf
        elif btype == 5 and blen >= 7 and intf is not None:   # endpoint
            addr, attr, mps, interval = struct.unpack('<BBHB', body[2:7])
            intf['ep_list'].append({'addr': addr, 'attr': attr,
                                    'max_packet': mps & 0x07ff,
                                    'interval': interval})
        elif btype == CS_INTERFACE and intf is not None:
            sub = body[2]
            if intf['class'] == CC_VIDEO and intf['subclass'] == SC_VIDEOSTREAMING:
                if sub == VS_INPUT_HEADER:
                    out['vs_num_formats'] = body[3]
                elif sub in (VS_FORMAT_UNCOMPRESSED, VS_FORMAT_MJPEG, VS_FORMAT_FRAME_BASED):
                    guid = body[5:21]
                    printable = guid.decode('ascii', 'replace').strip('\x00')
                    out['formats'].append({
                        'index': body[3], 'kind': FORMAT_NAMES.get(sub, hex(sub)),
                        'num_frames': body[4],
                        'guid': printable if printable.isprintable() else guid.hex(),
                    })
                elif sub in (VS_FRAME_UNCOMPRESSED, VS_FRAME_MJPEG, VS_FRAME_FRAME_BASED):
                    if blen < 21:
                        i += blen
                        continue
                    (index, caps, w, h, minbr, maxbr, dflt) = struct.unpack('<BBHHIII', body[3:21])
                    # Only the uncompressed and MJPEG frame descriptors carry
                    # dwMaxVideoFrameBufferSize; the frame-based one goes straight
                    # to bFrameIntervalType.
                    size = None
                    if sub in (VS_FRAME_UNCOMPRESSED, VS_FRAME_MJPEG) and blen >= 25:
                        size = struct.unpack('<I', body[21:25])[0]
                    out['frames'].append({'index': index, 'width': w, 'height': h,
                                          'default_interval': dflt,
                                          'max_frame_size': size})
        i += blen
    return out


def describe(dev):
    raw = raw_config_descriptor(dev)
    info = parse_descriptors(raw)
    speed = {1: 'low', 2: 'full', 3: 'high', 4: 'super'}.get(dev.speed, dev.speed)
    print('device   %04x:%04x  bus %s  address %s  speed %s' % (
        dev.idVendor, dev.idProduct, dev.bus, dev.address, speed))
    try:
        print('strings  manufacturer=%r product=%r' % (
            dev.manufacturer or '', dev.product or ''))
    except usb.core.USBError:
        print('strings  (blocked by the kernel driver)')
    print('interfaces')
    for it in info['interfaces']:
        eps = ' '.join('ep%02x/%s/mps %d' % (
            e['addr'], 'bulk' if (e['attr'] & 3) == 2 else 'int' if (e['attr'] & 3) == 3 else 'iso' if (e['attr'] & 3) == 1 else 'ctrl',
            e['max_packet']) for e in it['ep_list'])
        print('  %d alt %d  class %02x/%02x/%02x  %s' % (
            it['number'], it['alt'], it['class'], it['subclass'], it['protocol'],
            eps or '(no endpoint)'))
    print('UVC')
    print('  formats: %d' % info.get('vs_num_formats', 0))
    for f in info['formats']:
        print('    index %d  %s  guid=%s  frames=%d' % (
            f['index'], f['kind'], f['guid'], f['num_frames']))
    for fr in info['frames']:
        fps = 1e7 / fr['default_interval'] if fr['default_interval'] else 0
        print('    frame %d  %dx%d  %.2f fps  max %s bytes' % (
            fr['index'], fr['width'], fr['height'], fps, fr['max_frame_size']))
    return info, raw


def pick_vs(info, alt_wanted=None):
    """Streaming interface plus the alternate setting that carries the endpoint."""
    vs = info['vs']
    if vs is None:
        raise SystemExit('no UVC streaming interface found')
    candidates = [i for i in info['interfaces']
                  if i['number'] == vs['number'] and i['ep_list']]
    if not candidates:
        raise SystemExit('streaming interface %d has no alternate setting with an endpoint'
                         % vs['number'])
    if alt_wanted is not None:
        for c in candidates:
            if c['alt'] == alt_wanted:
                return c
        raise SystemExit('alternate setting %d not found' % alt_wanted)
    return candidates[0]


def set_cur(dev, selector, intf, payload):
    dev.ctrl_transfer(0x21, 0x01, selector << 8, intf, payload)


def get_cur(dev, selector, intf, size=34):
    return bytes(dev.ctrl_transfer(0xa1, 0x81, selector << 8, intf, size))


def stream(args):
    dev = find()
    info, _ = describe(dev)
    vs = pick_vs(info, args.alt)
    intf, alt, ep_addr = vs['number'], vs['alt'], vs['ep_list'][0]['addr']
    ep = next(e for e in vs['ep_list'] if e['addr'] & 0x80)
    print('\nstreaming on interface %d alt %d, endpoint 0x%02x (%s)' % (
        intf, alt, ep['addr'], 'bulk' if (ep['attr'] & 3) == 2 else 'other'))

    try:
        if dev.is_kernel_driver_active(intf):
            print('driver   interface %d is held by a system driver, seizing it' % intf)
            dev.detach_kernel_driver(intf)
    except usb.core.USBError as exc:
        print('seize    failed: %s' % exc)
        print('         on macOS this needs root: sudo %s stream ...' % sys.argv[0])

    try:
        usb.util.claim_interface(dev, intf)
    except usb.core.USBError as exc:
        raise SystemExit('cannot claim interface %d: %s\n'
                         'The Apple UVC driver (UVCAssistant) holds it. Close any app using the'
                         ' camera and retry as root; if it still fails, this Mac cannot be the UVC'
                         ' host and the stream has to be verified on Windows or Linux.' % (intf, exc))

    ctrl = bytearray(PROBE.pack(1, args.format, args.frame, args.interval,
                                0, 0, 0, 0, 0, args.max_frame, args.max_payload,
                                48000000, 3, 1, 1, 1))
    print('request format %d frame %d interval %d (%.2f fps) maxframe %d maxpayload %d' % (
        args.format, args.frame, args.interval, 1e7 / args.interval if args.interval else 0,
        args.max_frame, args.max_payload))
    set_cur(dev, 0x01, intf, ctrl)
    got = get_cur(dev, 0x01, intf)
    if len(got) < PROBE.size:
        raise SystemExit('GET_CUR(PROBE) returned %d bytes: %s' % (len(got), got.hex()))
    negotiated = bytearray(got[:PROBE.size])
    values = PROBE.unpack(negotiated)
    print('probe   format %d frame %d interval %d (%.2f fps) maxframe %d maxpayload %d' % (
        values[1], values[2], values[3], 1e7 / values[3] if values[3] else 0,
        values[9], values[10]))
    if values[1] != args.format or values[2] != args.frame:
        raise SystemExit('device negotiated unexpected format/frame: got %d/%d, wanted %d/%d' % (
            values[1], values[2], args.format, args.frame))
    if values[9] != args.max_frame or values[3] != args.interval:
        print('note    device adjusted probe parameters (interval %d -> %d, maxframe %d -> %d); committing negotiated values' % (
            args.interval, values[3], args.max_frame, values[9]))

    dev.set_interface_altsetting(interface=intf, alternate_setting=alt)
    set_cur(dev, 0x02, intf, negotiated)
    print('commit  sent (negotiated), alt %d selected, reading for %d s' % (alt, args.seconds))

    # pyusb endpoint objects, not the descriptor dicts parsed above.
    cfg = dev.get_active_configuration()
    usbif = next((i for i in cfg
                  if i.bInterfaceNumber == intf and i.bAlternateSetting == alt), None)
    if usbif is None:
        raise SystemExit('interface %d alt %d not found in pyusb view' % (intf, alt))
    endpoint = usb.util.find_descriptor(
        usbif, custom_match=lambda e: e.bEndpointAddress == ep['addr'])
    if endpoint is None:
        raise SystemExit('endpoint 0x%02x not found on interface %d alt %d'
                         % (ep['addr'], intf, alt))

    out = open(args.out, 'wb') if args.out else None
    frames = packets = total = 0
    started = time.time()
    last_report = started
    try:
        while time.time() - started < args.seconds:
            try:
                data = bytes(endpoint.read(args.read_size, timeout=args.timeout_ms))
            except usb.core.USBTimeoutError:
                continue
            except usb.core.USBError as exc:
                print('  read stopped: %s' % exc)
                break
            if len(data) < 2:
                continue
            packets += 1
            header = data[1]
            header_len = data[0] if 2 <= data[0] <= len(data) else 2
            payload = data[header_len:]
            if payload and out:
                out.write(payload)
            total += len(payload)
            if header & 0x02:                        # EOF: end of this access unit
                frames += 1
            now = time.time()
            if now - last_report >= 2.0:
                print('  %.1fs  packets %d  frames %d  %.2f MB (%.2f Mbps)' % (
                    now - started, packets, frames, total / 1048576.0,
                    total * 8 / (now - started) / 1e6))
                last_report = now
    except KeyboardInterrupt:
        pass
    finally:
        try:                                        # stream off, then zero bandwidth
            set_cur(dev, 0x01, intf, bytearray(PROBE.pack(0, args.format, args.frame, args.interval,
                                                         0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0)))
            dev.set_interface_altsetting(interface=intf, alternate_setting=0)
        except usb.core.USBError:
            pass
        usb.util.release_interface(dev, intf)
        if out:
            out.close()

    elapsed = time.time() - started
    print('\nresult  %d packets, %d frames in %.1f s -> %.2f fps, %.2f MB, %.2f Mbps' % (
        packets, frames, elapsed, frames / elapsed if elapsed else 0,
        total / 1048576.0, total * 8 / elapsed / 1e6 if elapsed else 0))
    if args.out:
        print('saved   %s' % args.out)
    if frames == 0:
        raise SystemExit('no frame completed: the device never sent an EOF packet')


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest='cmd', required=True)

    sub.add_parser('info', help='dump descriptors without claiming anything')

    p = sub.add_parser('stream', help='drive probe/commit and capture the H.264 stream')
    p.add_argument('--seconds', type=float, default=10.0)
    p.add_argument('--out', default='build/capture/uvc.h264')
    p.add_argument('--alt', type=int, default=None)
    p.add_argument('--format', type=int, default=1)
    p.add_argument('--frame', type=int, default=1)
    p.add_argument('--interval', type=int, default=333667, help='100ns units, 333667 = 29.97 fps')
    p.add_argument('--max-frame', type=int, default=2 * 1024 * 1024)
    p.add_argument('--max-payload', type=int, default=16384)
    p.add_argument('--read-size', type=int, default=32768)
    p.add_argument('--timeout-ms', type=int, default=2000)

    args = ap.parse_args()
    if args.cmd == 'info':
        dev = find()
        describe(dev)
    else:
        if args.out:
            os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
        stream(args)


if __name__ == '__main__':
    main()
