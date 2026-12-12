#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Build the audited USB-Ethernet RAM recovery initrd (no telnet, no autoreflash)."""
import hashlib
import json
import lzma
import os
import pathlib
import stat
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "scripts"))
from pack_usb_backup_initrd import encode, parse  # noqa: E402


def sha256_bytes(data):
    return hashlib.sha256(data).hexdigest()


def main():
    audit = ROOT / "build/recovery-audit"
    dst = ROOT / "build/win-recovery-bootstrap"
    dst.mkdir(parents=True, exist_ok=True)

    # 1. Syntax-check recovery init script
    init_path = ROOT / "diagnostics/usb-recovery/init"
    subprocess.run(["sh", "-n", str(init_path)], check=True)

    # 2. Compile static ARM netpipe with Zig 0.13.0
    netpipe_c = ROOT / "diagnostics/usb-recovery/netpipe.c"
    netpipe_arm = dst / "netpipe-arm"
    env = os.environ.copy()
    env["ZIG_GLOBAL_CACHE_DIR"] = str(ROOT / "build/zig-cache")
    env["ZIG_LOCAL_CACHE_DIR"] = str(ROOT / "build/zig-local-cache")
    subprocess.run(
        [
            str(ROOT / ".venv/bin/python"),
            "-m",
            "ziglang",
            "cc",
            "-target",
            "arm-linux-musleabi",
            "-mcpu=cortex_a9",
            "-static",
            "-Os",
            "-Wall",
            "-Wextra",
            "-Werror",
            str(netpipe_c),
            "-o",
            str(netpipe_arm),
        ],
        check=True,
        env=env,
    )

    # Verify ARM static ELF header
    elf = netpipe_arm.read_bytes()
    assert elf[:4] == b"\x7fELF" and elf[4] == 1 and elf[18] == 40, "Not 32-bit ARM ELF"

    # 3. Repack audited initrd from verified upstream base
    original = (audit / "initrd-h4s.lzma").read_bytes()
    expected = json.loads((audit / "audit-manifest.json").read_text())["files"]["initrd-h4s.lzma"]
    assert sha256_bytes(original) == expected, "Source initrd hash mismatch"

    entries = list(parse(lzma.decompress(original)))
    remove = {
        "usr/bin/autoreflash.sh",
        "usr/bin/careful_unpacker",
        "usr/sbin/telnetd",
        "usr/sbin/ftpd",
        "usr/sbin/udhcpd",
    }
    kept = []
    for name, fields, payload in entries:
        if name in remove:
            continue
        if name.startswith("etc/recovery/") and name != "etc/recovery/refmtd.txt":
            continue
        if name == "init":
            payload = init_path.read_bytes()
        kept.append((name, fields, payload))

    assert sum(n == "init" for n, _, _ in kept) == 1
    assert sum(n == "etc/recovery/refmtd.txt" for n, _, _ in kept) == 1
    assert sum(n == "usr/sbin/nandwrite" for n, _, _ in kept) == 1
    assert sum(n == "usr/sbin/nanddump" for n, _, _ in kept) == 1
    assert sum(n == "usr/sbin/flash_eraseall" for n, _, _ in kept) == 1

    fields = [0, stat.S_IFREG | 0o755, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0]
    kept.append(("bin/netpipe", fields, elf))

    archive = encode(kept + [("TRAILER!!!", [0] * 13, b"")])
    assert len(list(parse(archive))) == len(kept)

    result = lzma.compress(
        archive,
        format=lzma.FORMAT_ALONE,
        filters=[{"id": lzma.FILTER_LZMA1, "dict_size": 1 << 23, "lc": 3, "lp": 0, "pb": 2}],
    )
    out_initrd = dst / "initrd-h4-recovery-audited.lzma"
    out_initrd.write_bytes(result)

    cmdline = (
        "mem=500M@0x00500000 root=/dev/ram0 init=/init console=tty0 "
        "mtdparts=ambarella_nand:507008k(firmware_raw),-(calibration_data)ro "
    )
    manifest = {
        "purpose": "Audited HERO4 Black v03.00.00 NAND recovery over USB Ethernet (no telnet, no autoreflash, pre+post SHA256)",
        "upstream_commit": json.loads((audit / "upstream-commit.json").read_text())["sha"],
        "source_initrd_sha256": expected,
        "kernel_cmdline": cmdline,
        "files": {
            "initrd-h4-recovery-audited.lzma": sha256_bytes(result),
            "netpipe-arm": sha256_bytes(elf),
            "init": sha256_bytes(init_path.read_bytes()),
        },
    }
    (dst / "recovery-bootstrap-manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(json.dumps(manifest, indent=2))


if __name__ == "__main__":
    main()
