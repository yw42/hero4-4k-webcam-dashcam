#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Audited Windows libusb loader for GoPro HERO4 (4255:0009) RAM environments.

Derived 1:1 from build/usb-backup-bootstrap/{gpboot.c,gp_api.c,gp_ddr.c,gp_lcd.c}
(upstream evilwombat/gopro-usb-tools@d1aa2bdf33710c79613a8cc461deebd88bac7ef9).
Uses ctypes direct libusb_control_transfer for full-speed loading and verifies
SHA256 hashes of every payload against the manifest before sending any USB write.
"""
import argparse
import ctypes
import datetime
import hashlib
import json
import pathlib
import struct
import sys
import time

# Exact hero4_ddr_init_seq from build/usb-backup-bootstrap/gp_ddr.c (lines 306-489)
# Each entry is (addr, val) followed by 10ms delay except where omitted (here every write has SEQ_DELAY except final).
HERO4_DDR_INIT_SEQ = [
    ("W", 0x701702B0, 0x14100000), ("D",),
    ("W", 0x70170258, 0x1), ("D",),
    ("W", 0x70170258, 0x0), ("D",),
    ("W", 0x701702B0, 0x14100001), ("D",),
    ("W", 0x701702B0, 0x14100011), ("D",),
    ("W", 0x70170258, 0x1), ("D",),
    ("W", 0x70170258, 0x0), ("D",),
    ("W", 0x701702B0, 0x14100001), ("D",),
    ("W", 0x701702B8, 0x3F710000), ("D",),
    ("W", 0x6001B018, 0x5DC0), ("D",),
    ("W", 0x70170258, 0x1), ("D",),
    ("W", 0x70170258, 0x0), ("D",),
    ("W", 0x70170000, 0x08100000), ("D",),
    ("W", 0x70170258, 0x1), ("D",),
    ("W", 0x70170258, 0x0), ("D",),
    ("W", 0x70170000, 0x08100001), ("D",),
    ("W", 0x70170000, 0x08100011), ("D",),
    ("W", 0x70170258, 0x1), ("D",),
    ("W", 0x70170258, 0x0), ("D",),
    ("W", 0x70170000, 0x08100001), ("D",),
    ("W", 0x70170118, 0x1), ("D",),
    ("W", 0x70170258, 0x1), ("D",),
    ("W", 0x70170258, 0x0), ("D",),
    ("W", 0x70170068, 0x3), ("D",),
    ("W", 0x7000902C, 0x1), ("D",),
    ("W", 0x70009028, 0x20), ("D",),
    ("W", 0x701700DC, 0x1B100000), ("D",),
    ("W", 0x70170110, 0x3F710000), ("D",),
    ("W", 0x70170114, 0x68300), ("D",),
    ("W", 0x701700DC, 0x1B100001), ("D",),
    ("W", 0x701700DC, 0x1B100000), ("D",),
    ("W", 0x70170090, 0x202020), ("D",),
    ("W", 0x70170094, 0x202020), ("D",),
    ("W", 0x701700F0, 0x202020), ("D",),
    ("W", 0x701700F4, 0x202020), ("D",),
    ("W", 0x7017023C, 0x8009), ("D",),
    ("W", 0x70170240, 0x8009), ("D",),
    ("W", 0x70170244, 0x8009), ("D",),
    ("W", 0x70170248, 0x8009), ("D",),
    ("W", 0x70170158, 0x12E50000), ("D",),
    ("W", 0x70170068, 0x0), ("D",),
    ("W", 0x70170258, 0x1), ("D",),
    ("W", 0x70170258, 0x0), ("D",),
    ("W", 0x70170068, 0x2), ("D",),
    ("W", 0x70170258, 0x1), ("D",),
    ("W", 0x70170258, 0x0), ("D",),
    ("W", 0x70170220, 0x10A), ("D",),
    ("W", 0x70170258, 0x1), ("D",),
    ("W", 0x70170258, 0x0), ("D",),
    ("W", 0x6000402C, 0xC0000000), ("D",),
    ("W", 0x60004004, 0x8009B), ("D",),
    ("W", 0x60004008, 0x28DA6A9D), ("D",),
    ("W", 0x6000400C, 0x002E2A79), ("D",),
    ("W", 0x60004010, 0x51), ("D",),
    ("W", 0x60004030, 0xE4), ("D",),
    ("W", 0x60004020, 0xA0), ("D",),
    ("W", 0x60004028, 0x60), ("D",),
    ("W", 0x60004024, 0x3F060031), ("D",),
    ("W", 0x70170258, 0x1), ("D",),
    ("W", 0x70170258, 0x0), ("D",),
    ("W", 0x60004000, 0x4), ("D",),
    ("W", 0x70170258, 0x1), ("D",),
    ("W", 0x70170258, 0x0), ("D",),
    ("W", 0x60004018, 0x13F0001), ("D",),
    ("W", 0x70170258, 0x1), ("D",),
    ("W", 0x70170258, 0x0), ("D",),
    ("W", 0x60004018, 0x10100C3), ("D",),
    ("W", 0x60004018, 0x1020006), ("D",),
    ("W", 0x60004018, 0x1030003), ("D",),
    ("W", 0x60004000, 0x6), ("D",),
    ("W", 0x60004000, 0x42), ("D",),
    ("W", 0x70170258, 0x1), ("D",),
    ("W", 0x70170258, 0x0), ("D",),
    ("W", 0x70170220, 0x0A), ("D",),
    ("W", 0x70170258, 0x1), ("D",),
    ("W", 0x70170258, 0x0), ("D",),
    ("W", 0x60004014, 0x8), ("D",),
    ("W", 0x70170258, 0x1), ("D",),
    ("W", 0x70170258, 0x0), ("D",),
    ("W", 0x60004000, 0x46), ("D",),
    ("W", 0x70170258, 0x1), ("D",),
    ("W", 0x70170258, 0x0), ("D",),
    ("W", 0x60004000, 0x6), ("D",),
    ("W", 0x60004014, 0x20), ("D",),
    ("W", 0x60004014, 0x4), ("D",),
    ("W", 0x60004020, 0xFAA340F0), ("D",),
    ("W", 0x60004028, 0x26), ("D",),
    ("W", 0x60004018, 0x0), ("D",),
    ("W", 0x60004000, 0x7), ("D",),
    ("W", 0x70170258, 0x1), ("D",),
    ("W", 0x70170258, 0x0),
]

HERO4_INIT_GPIOS = [
    (0x70170270, 0x00000000), (0x70170274, 0x00000000), (0x70170278, 0x0000001E),
    (0x7017027C, 0x00000000), (0x70170280, 0x00000000), (0x70170284, 0x00000000),
    (0x70170288, 0x00000000), (0x7017028C, 0x00000000), (0x70170290, 0x00000000),
    (0x70170294, 0x00000000),
    (0x7000D080, 0x40800000), (0x7000D084, 0x00000200), (0x7000D088, 0x08000000),
    (0x7000D08C, 0x00000000), (0x7000D090, 0x00000000), (0x7000D094, 0x00000000),
    (0x7000D098, 0x00000000), (0x7000D09C, 0x00000000), (0x7000D0A0, 0x00000000),
    (0x7000D0A4, 0x00000000),
    (0x70009000, 0xC004CCEF), (0x70009004, 0xF0003800), (0x70009018, 0x001DC47F),
    (0x70009028, 0xFFFEFFFF), (0x7000902C, 0xFFFFFFFF),
    (0x7000A000, 0x00348DB0), (0x7000A004, 0x0040F180), (0x7000A018, 0x003C000A),
    (0x7000A028, 0xFFFFFFFF), (0x7000A02C, 0xFFFFFFFF),
    (0x7000E000, 0x65CD4004), (0x7000E004, 0xF0000000), (0x7000E018, 0x00CFEFEE),
    (0x7000E028, 0xFFFFF01F), (0x7000E02C, 0xFFFFFFFF),
    (0x70010000, 0x80000000), (0x70010004, 0x00000000), (0x70010018, 0x0000000F),
    (0x70010028, 0xFFFFFFFF), (0x7001002C, 0xFFFFFFFF),
    (0x70011000, 0x00000101), (0x70011004, 0x00000201), (0x70011018, 0x00000000),
    (0x70011028, 0x000007FF), (0x7001102C, 0xFFFFFFFF),
]

HERO4_INIT_NAND = [
    (0x6000A050, 0),
    (0x6000108C, 0),
    (0x60001150, 0),
    (0x6000108C, 0),
    (0x60001150, 0),
    (0x60001128, 0x20202020),
    (0x6000112C, 0x20202020),
    (0x60001130, 0x20204020),
    (0x60001134, 0x20202020),
    (0x60001138, 0x20202020),
    (0x6000113C, 0x20202020),
    (0x600010A0, 0x80000094),
    (0x6000115C, 0),
    (0x600010A4, 0),
    (0x60001000, 0x54),
    (0x60001120, 0x07E80170),
]

HERO4_RESET_CORTEX = [
    (0x6001D004, 0x6C),
    (0x701702DC, 0x06),
    (0x701702DC, 0x00),
    (0x6001D004, 0x0C),
]

READONLY_CMDLINE = (
    "mem=500M@0x00500000 root=/dev/ram0 init=/init console=tty0 "
    "mtdparts=ambarella_nand:-(nand_full)ro "
)


class FastAmbaUSB:
    def __init__(self, dev, backend):
        self.dev = dev
        self.backend = backend
        self.dev._ctx.managed_open()
        self.handle = self.dev._ctx.handle.handle
        self.lib = backend.lib
        self.ctrl = self.lib.libusb_control_transfer
        self.buf12 = (ctypes.c_ubyte * 12)()
        self.buf4 = (ctypes.c_ubyte * 4)()

    def read_reg(self, addr):
        if addr & 3:
            raise ValueError(f"Unaligned read addr 0x{addr:08x}")
        ret = self.ctrl(
            self.handle,
            0xC0,
            0,
            (addr >> 16) & 0xFFFF,
            addr & 0xFFFF,
            self.buf4,
            4,
            3000,
        )
        if ret != 4:
            raise RuntimeError(f"read_reg(0x{addr:08x}) failed: ret={ret}")
        return (
            self.buf4[0]
            | (self.buf4[1] << 8)
            | (self.buf4[2] << 16)
            | (self.buf4[3] << 24)
        )

    def write_reg(self, addr, val):
        if addr & 3:
            raise ValueError(f"Unaligned write addr 0x{addr:08x}")
        struct.pack_into("<III", self.buf12, 0, 0x30000000, addr & 0xFFFFFFFF, val & 0xFFFFFFFF)
        ret = self.ctrl(self.handle, 0x40, 0, 0, 0, self.buf12, 12, 3000)
        if ret != 12:
            raise RuntimeError(f"write_reg(0x{addr:08x}, 0x{val:08x}) failed: ret={ret}")

    def exec_addr(self, addr):
        struct.pack_into("<III", self.buf12, 0, 0x00010000, addr & 0xFFFFFFFF, 0)
        ret = self.ctrl(self.handle, 0x40, 0, 0, 0, self.buf12, 12, 1000)
        if ret != 12:
            raise RuntimeError(f"exec_addr(0x{addr:08x}) failed: ret={ret}")

    def write_byte(self, addr, val):
        word = addr & ~3
        offset = addr & 3
        tmp = self.read_reg(word)
        mask = 0xFF << (offset * 8)
        tmp = (tmp & ~mask) | ((val & 0xFF) << (offset * 8))
        self.write_reg(word, tmp)

    def write_string(self, addr, s):
        raw = s.encode("ascii") + b"\x00"
        for i, b in enumerate(raw):
            self.write_byte(addr + i, b)

    def load_file(self, path, base_addr):
        data = pathlib.Path(path).read_bytes()
        size = len(data)
        print(f"Loading {path} ({size} bytes) to 0x{base_addr:08x} ...", flush=True)
        t0 = time.monotonic()
        words = size // 4
        addr = base_addr
        ctrl = self.ctrl
        handle = self.handle
        buf12 = self.buf12
        pack_into = struct.pack_into
        # Pre-write constant opcode bytes 0..3 = 0x30000000 little-endian
        buf12[0] = 0x00
        buf12[1] = 0x00
        buf12[2] = 0x00
        buf12[3] = 0x30
        unpack_iter = struct.iter_unpack("<I", memoryview(data)[: words * 4])
        next_pct = 10
        for idx, (word_val,) in enumerate(unpack_iter):
            pack_into("<II", buf12, 4, addr, word_val)
            ret = ctrl(handle, 0x40, 0, 0, 0, buf12, 12, 3000)
            if ret != 12:
                raise RuntimeError(
                    f"load_file({path}) failed at offset {idx*4} addr 0x{addr:08x}: ret={ret}"
                )
            addr += 4
            if words >= 100 and (idx * 100) // words >= next_pct:
                dt = time.monotonic() - t0
                rate = ((idx + 1) * 4) / max(dt, 0.001) / 1024.0
                print(f"  {next_pct}% ({(idx+1)*4}/{size} bytes, {rate:.1f} KiB/s)", flush=True)
                next_pct += 10
        for i in range(words * 4, size):
            self.write_byte(base_addr + i, data[i])
        dt = time.monotonic() - t0
        print(f"  100% done in {dt:.1f}s ({size / max(dt, 0.001) / 1024.0:.1f} KiB/s)", flush=True)
        return size


def sha256_file(path):
    h = hashlib.sha256()
    with pathlib.Path(path).open("rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def init_ddr(usb_dev):
    print("Initializing HERO4 DDR ...", flush=True)
    for step in HERO4_DDR_INIT_SEQ:
        if step[0] == "W":
            usb_dev.write_reg(step[1], step[2])
        else:
            time.sleep(0.01)
    print("DDR init done.", flush=True)


def test_ddr(usb_dev, ddr_base=0xC0000000, count=1000, word_delay_s=0.0):
    magic1 = 3126727440
    magic2 = 13834356
    print(f"Quick 1-word DDR check at 0x{ddr_base:08x} ...", flush=True)
    usb_dev.write_reg(ddr_base, 0xA55A1234)
    got0 = usb_dev.read_reg(ddr_base)
    print(f"Quick 1-word DDR readback: 0x{got0:08x} (expect 0xa55a1234)", flush=True)
    if got0 != 0xA55A1234:
        raise RuntimeError(f"Quick DDR check failed: got 0x{got0:08x}")
    print(f"Testing DDR ({count} words at 0x{ddr_base:08x}, delay={word_delay_s}s) ...", flush=True)
    t0 = time.monotonic()
    for i in range(count):
        addr = ddr_base + i * 4
        expect = ((((i * magic2) & 0xFFFFFFFF) ^ magic1) * i) & 0xFFFFFFFF
        usb_dev.write_reg(addr, expect)
        if word_delay_s > 0:
            time.sleep(word_delay_s)
        if (i + 1) % 200 == 0:
            print(f"  wrote {i+1}/{count} ({time.monotonic()-t0:.2f}s)", flush=True)
    for i in range(count):
        addr = ddr_base + i * 4
        expect = ((((i * magic2) & 0xFFFFFFFF) ^ magic1) * i) & 0xFFFFFFFF
        got = usb_dev.read_reg(addr)
        if got != expect:
            raise RuntimeError(
                f"DDR mismatch at 0x{addr:08x}: expected 0x{expect:08x}, got 0x{got:08x}"
            )
        if word_delay_s > 0:
            time.sleep(word_delay_s)
        if (i + 1) % 200 == 0:
            print(f"  read  {i+1}/{count} ({time.monotonic()-t0:.2f}s)", flush=True)
    dt = time.monotonic() - t0
    print(f"DDR test PASSED ({count*2} transfers in {dt:.2f}s, {count*2/max(dt,0.001):.0f} xfers/s).", flush=True)


def write_atags(usb_dev, cmdline, initrd_addr, initrd_size, tag_addr):
    if initrd_size:
        cmdline_buf = f"{cmdline} initrd=0x{initrd_addr:08x},0x{initrd_size:08x}"
    else:
        cmdline_buf = cmdline
    if len(cmdline_buf) >= 256:
        raise ValueError("Kernel cmdline too long")
    cmd_tag_len = 2 + (len(cmdline_buf) + 3) // 4
    usb_dev.write_reg(tag_addr + 0x00, 0x00000002)
    usb_dev.write_reg(tag_addr + 0x04, 0x54410001)
    usb_dev.write_reg(tag_addr + 0x08, cmd_tag_len)
    usb_dev.write_reg(tag_addr + 0x0C, 0x54410009)
    usb_dev.write_string(tag_addr + 0x10, cmdline_buf)
    usb_dev.write_reg(tag_addr + 0x08 + cmd_tag_len * 4, 0x00000000)
    usb_dev.write_reg(tag_addr + 0x0C + cmd_tag_len * 4, 0x00000000)
    print(f"ATAGS written at 0x{tag_addr:08x}: {cmdline_buf!r}", flush=True)


def main():
    p = argparse.ArgumentParser()
    mode = p.add_mutually_exclusive_group(required=True)
    mode.add_argument("--ddr-test-only", action="store_true", help="Init DDR and run 1000-word R/W test only")
    mode.add_argument("--h4-backup", action="store_true", help="Load audited read-only RAM Linux from bootstrap dir")
    mode.add_argument("--custom-ram", action="store_true", help="Load audited custom RAM initrd with explicit SHA256 + cmdline")
    p.add_argument("--bootstrap-dir", type=pathlib.Path, default=pathlib.Path("build/usb-backup-bootstrap"))
    p.add_argument("--initrd", type=pathlib.Path, help="Initrd path for --custom-ram")
    p.add_argument("--initrd-sha256", help="Expected SHA256 for --custom-ram initrd")
    p.add_argument("--cmdline", help="Kernel cmdline for --custom-ram")
    p.add_argument("--reset", action="store_true", help="Call libusb reset_device before init")
    p.add_argument("--skip-ddr-init", action="store_true", help="Skip DDR init sequence if DDR is already initialized")
    args = p.parse_args()

    repo_root = pathlib.Path(__file__).resolve().parents[1]
    bdir = args.bootstrap_dir if args.bootstrap_dir.is_absolute() else (repo_root / args.bootstrap_dir)

    manifest = json.loads((bdir / "backup-manifest.json").read_text(encoding="utf-8"))
    if args.h4_backup or args.custom_ram:
        for rel in ("zImage-h4-recovery", "evilcortex/evilcortex"):
            fpath = bdir / rel
            actual = sha256_file(fpath)
            expected = manifest["files"][rel]
            if actual != expected:
                raise RuntimeError(f"SHA256 mismatch for {rel}: got {actual}, want {expected}")
            print(f"Verified {rel}: {actual[:16]}...", flush=True)

        if args.h4_backup:
            initrd_path = bdir / "initrd-h4s.lzma"
            expected_initrd = manifest["files"]["initrd-h4s.lzma"]
            cmdline = READONLY_CMDLINE
        else:
            if not args.initrd or not args.initrd_sha256 or not args.cmdline:
                raise SystemExit("--custom-ram requires --initrd, --initrd-sha256, and --cmdline")
            if "autoreflash" in args.cmdline:
                raise SystemExit("Refusing unreviewed autoreflash cmdline")
            initrd_path = args.initrd if args.initrd.is_absolute() else (repo_root / args.initrd)
            expected_initrd = args.initrd_sha256.lower()
            cmdline = args.cmdline

        actual_initrd = sha256_file(initrd_path)
        if actual_initrd != expected_initrd:
            raise RuntimeError(f"SHA256 mismatch for initrd: got {actual_initrd}, want {expected_initrd}")
        print(f"Verified initrd {initrd_path.name}: {actual_initrd[:16]}...", flush=True)

    import libusb_package
    import usb.backend.libusb1
    import usb.core

    backend = usb.backend.libusb1.get_backend(find_library=libusb_package.find_library)
    dev = usb.core.find(idVendor=0x4255, idProduct=0x0009, backend=backend)
    if dev is None:
        raise RuntimeError("HERO4 4255:0009 not found")

    amba = FastAmbaUSB(dev, backend)
    if args.reset:
        try:
            dev.reset()
            print("USB reset_device OK", flush=True)
        except Exception as exc:
            print(f"USB reset_device warning: {exc!r}", flush=True)
    reg = amba.read_reg(0x701702B0)
    print(f"Pre-init reg 0x701702B0 = 0x{reg:08x}", flush=True)

    if not args.skip_ddr_init:
        init_ddr(amba)
    else:
        print("Skipping DDR init (--skip-ddr-init); verifying existing DDR ...", flush=True)
    test_ddr(amba, 0xC0000000, 1000)

    if args.ddr_test_only:
        print("DDR_TEST_ONLY_PASS", flush=True)
        return 0

    print("Initializing HERO4 NAND controller ...", flush=True)
    for addr, val in HERO4_INIT_NAND:
        amba.write_reg(addr, val)

    print("Initializing HERO4 GPIOs (pre-load) ...", flush=True)
    for addr, val in HERO4_INIT_GPIOS:
        amba.write_reg(addr, val)

    a9_addr = lambda a: a & 0x3FFFFFFF
    initrd_base = 0xC7000000
    atag_base = 0xC0500100
    zreladdr = 0xC0508000

    amba.load_file(bdir / "evilcortex/evilcortex", 0xC0000000)
    amba.load_file(bdir / "zImage-h4-recovery", zreladdr)
    initrd_size = amba.load_file(initrd_path, initrd_base)

    amba.write_reg(0xC0000004, a9_addr(zreladdr))
    amba.write_reg(0xC0000008, a9_addr(atag_base))
    amba.write_reg(0xC000000C, 4121)
    write_atags(amba, cmdline, a9_addr(initrd_base), initrd_size, atag_base)

    print("Initializing HERO4 GPIOs (post-load) ...", flush=True)
    for addr, val in HERO4_INIT_GPIOS:
        amba.write_reg(addr, val)

    print("Bringing Cortex-A9 CPUs online ...", flush=True)
    for addr, val in HERO4_RESET_CORTEX:
        amba.write_reg(addr, val)

    print("Putting ARM11 into branch-to-self to release USB ...", flush=True)
    amba.write_reg(0xDFFFFFF0, 0xEAFFFFFE)
    amba.exec_addr(0xDFFFFFF0)
    print("BOOT_DISPATCHED", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
