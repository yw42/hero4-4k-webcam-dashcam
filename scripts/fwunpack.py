#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Read the Ambarella container sequentially; reject gaps and bad CRCs."""
import pathlib
import struct
import sys
import zlib

GLOBAL_HEADER_SIZE = 224
SECTION_HEADER_SIZE = 256
MAGIC = bytes.fromhex('90eb24a3')

def sections(buf):
    if len(buf) < GLOBAL_HEADER_SIZE or struct.unpack_from('<I', buf)[0] != zlib.crc32(buf[GLOBAL_HEADER_SIZE:]):
        raise ValueError('global CRC mismatch or truncated image')
    pos = GLOBAL_HEADER_SIZE
    result = []
    while pos < len(buf):
        if pos + SECTION_HEADER_SIZE > len(buf):
            raise ValueError('truncated section header')
        crc, version, date, length, addr, flags = struct.unpack_from('<6I', buf, pos)
        start = pos + SECTION_HEADER_SIZE
        if buf[pos+24:pos+28] != MAGIC or not length or start + length > len(buf):
            raise ValueError('invalid section bounds or magic')
        if zlib.crc32(buf[start:start+length]) != crc:
            raise ValueError('section CRC mismatch')
        result.append(dict(hdr=pos, start=start, length=length, crc=crc,
                           version=version, date=date, addr=addr, flags=flags))
        pos = start + length
    return result

if __name__ == '__main__':
    data = pathlib.Path(sys.argv[1]).read_bytes()
    for i, s in enumerate(sections(data)):
        print(i, s)
        if len(sys.argv) == 3:
            out = pathlib.Path(sys.argv[2]); out.mkdir(parents=True, exist_ok=True)
            (out / f'section_{i}').write_bytes(data[s['start']:s['start']+s['length']])
