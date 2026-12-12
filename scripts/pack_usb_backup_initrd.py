#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Repack the audited initrd with a RAM-only read endpoint, never a flasher."""
import hashlib
import json
import lzma
import pathlib
import stat

ROOT = pathlib.Path(__file__).resolve().parent.parent


def parse(data):
    offset = 0
    names = set()
    while offset + 110 <= len(data):
        header = data[offset:offset + 110]
        if header[:6] != b'070701':
            raise ValueError('Expected newc CPIO')
        fields = [int(header[6 + i * 8:14 + i * 8], 16) for i in range(13)]
        size, namesize = fields[6], fields[11]
        name = data[offset + 110:offset + 110 + namesize - 1].decode()
        start = (offset + 110 + namesize + 3) & ~3
        if start + size > len(data):
            raise ValueError('Truncated archive')
        offset = (start + size + 3) & ~3
        if name == 'TRAILER!!!':
            return
        if name in names or name.startswith('/') or '..' in pathlib.PurePosixPath(name).parts:
            raise ValueError('Unsafe or duplicate CPIO path')
        names.add(name)
        yield name, fields, data[start:start + size]
    raise ValueError('No CPIO trailer')


def encode(entries):
    out = bytearray()
    for name, fields, payload in entries:
        fields = list(fields)
        fields[6], fields[11], fields[12] = len(payload), len(name.encode()) + 1, 0
        out.extend(b'070701' + ''.join(f'{v:08x}' for v in fields).encode())
        out.extend(name.encode() + b'\0')
        out.extend(b'\0' * (-len(out) % 4))
        out.extend(payload)
        out.extend(b'\0' * (-len(out) % 4))
    return bytes(out)


def main():
    audit = ROOT / 'build/recovery-audit'
    dst = ROOT / 'build/usb-backup-bootstrap'
    original = (audit / 'initrd-h4s.lzma').read_bytes()
    expected = json.loads((audit / 'audit-manifest.json').read_text())['files']['initrd-h4s.lzma']
    assert hashlib.sha256(original).hexdigest() == expected
    entries = list(parse(lzma.decompress(original)))
    remove = {'usr/bin/autoreflash.sh', 'usr/bin/careful_unpacker',
              'usr/sbin/telnetd', 'usr/sbin/ftpd', 'usr/sbin/udhcpd',
              'usr/sbin/nandwrite', 'usr/sbin/flash_eraseall', 'usr/sbin/flashcp'}
    kept = [(n, f, d) for n, f, d in entries if n not in remove and not n.startswith('etc/recovery')]
    init = (ROOT / 'diagnostics/usb-backup/init').read_bytes()
    kept = [(n, f, init if n == 'init' else d) for n, f, d in kept]
    assert sum(n == 'init' for n, _, _ in kept) == 1
    executable = (dst / 'nand-backup-server').read_bytes()
    fields = [0, stat.S_IFREG | 0o755, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0]
    kept.append(('bin/nand-backup-server', fields, executable))
    archive = encode(kept + [('TRAILER!!!', [0] * 13, b'')])
    assert len(list(parse(archive))) == len(kept)
    result = lzma.compress(archive, format=lzma.FORMAT_ALONE,
                           filters=[{'id': lzma.FILTER_LZMA1, 'dict_size': 1 << 23,
                                     'lc': 3, 'lp': 0, 'pb': 2}])
    output = dst / 'initrd-h4s.lzma'
    with output.open('xb') as f:
        f.write(result)
    manifest = {
        'purpose': 'Read-only NAND backup environment, loaded into RAM only',
        'upstream_commit': json.loads((audit / 'upstream-commit.json').read_text())['sha'],
        'source_initrd_sha256': expected,
        'kernel_cmdline': 'mem=500M@0x00500000 root=/dev/ram0 init=/init console=tty0 mtdparts=ambarella_nand:-(nand_full)ro',
        'files': {n: hashlib.sha256((dst / n).read_bytes()).hexdigest() for n in
                  ['gpboot-backup', 'zImage-h4-recovery', 'initrd-h4s.lzma',
                   'evilcortex/evilcortex', 'nand-backup-server']},
        'limitations': ['Kernel/bootstrap runtime compatibility not yet tested on this unit',
                        'MTD writeable flag must be absent before NAND data endpoints function',
                        'Host build checks are not the webcam module verify_build.py checks'],
    }
    (dst / 'backup-manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
    print(json.dumps(manifest, indent=2))


if __name__ == '__main__':
    main()
